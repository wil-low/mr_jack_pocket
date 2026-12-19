#!/usr/bin/env python3
"""NN policy-head training (ml-plan step 4, doc/ml-plan.md).

Trains the variant-A MLP (128 -> 32 -> 74, tanh hidden — bounded
activations keep the step-5 int8 export clean) on a dataset produced by
tests/nn_data.cpp: soft-label cross-entropy against the teacher's root
scores, softmax over the LEGAL set only (the score vector is the target,
not a one-hot teacher move).

Framework decision (step 4): PyTorch — it is installed here (2.13, CUDA
available); numpy alone would need a hand-rolled optimiser for no gain.

Target orientation: the recorded scores are ALWAYS Mr Jack's perspective
(he maximises). The picking seat is recorded per row, so the training
utility is score * (+1 Mr Jack / -1 Investigator) — the net learns the
picking seat's preference directly (step 7 argmaxes its logits with no
flip).

Whole-game holdout: the dataset stores no game ids, but a game start is
exactly a row with turn == 1 && tokensUsed == 0 (turn never returns to 1
within a game — rules §5, MAX_TURNS 8 — and tokensUsed is 0 only before
the first move of a turn), so rows are grouped into games by decoding
those nnfeat fields (slots 75..78 / 84..87, LSB first) and whole games
are assigned to validation. Never states.

Validation metrics (plan step 4): top-1 agreement with the teacher's
argmax (the recorded teacherMove, first-max tie-break) and top-3
coverage, both over the legal moves only.

Checkpoint (host floats for step 5): torch.save of a dict with the
float32 CPU state_dict plus architecture/encoding metadata.

Usage:
  python3 nn_train.py DATASET [--out CKPT] [--epochs N] [--batch B]
                           [--lr R] [--holdout F] [--temperature T]
                           [--seed S]

Defaults: 30 epochs, batch 256, lr 1e-3, 10% of games held out,
temperature 1.0 (score spreads are modest — median 54 — so raw scores
need no rescaling; the median top-1 target mass at T=1 is ~0.5), seed
1234. The checkpoint default is DATASET with a .pt suffix.
"""
import argparse
import os
import struct
import sys

import numpy as np
import torch

MAGIC = 0x44504A4D  # 'M','J','P','D'
DATASET_VERSION = 2  # v1 datasets have the wrong teacher direction — reject
INPUT_SIZE = 128
MOVE_COUNT = 74
RECORD_SIZE = INPUT_SIZE + 3 + MOVE_COUNT * 3  # 353, see nn_data.cpp
HIDDEN = 32

# nnfeat slot bases (nnfeat.h): turn 75..78, tokensUsed 84..87, LSB first.
SLOT_TURN = 75
SLOT_TOKENS_USED = 84


def load_dataset(path):
    """Parse a nn_data binary dataset into numpy arrays."""
    raw = open(path, "rb").read()
    if len(raw) < 32:
        raise SystemExit("%s: truncated header" % path)
    magic, version, inputSize, recordSize = struct.unpack("<IIII", raw[:16])
    source = struct.unpack("<I", raw[16:20])[0]
    if magic != MAGIC:
        raise SystemExit("%s: bad magic %08X" % (path, magic))
    if version != DATASET_VERSION:
        raise SystemExit(
            "%s: dataset version %d, expected %d (v1 recorded the wrong "
            "teacher direction on Investigator picks — regenerate with "
            "tests/nn_data)" % (path, version, DATASET_VERSION))
    if inputSize != INPUT_SIZE or recordSize != RECORD_SIZE:
        raise SystemExit("%s: unexpected layout (inputSize=%d recordSize=%d)"
                         % (path, inputSize, recordSize))
    body = raw[32:]
    n = len(body) // RECORD_SIZE
    if len(body) % RECORD_SIZE:
        raise SystemExit("%s: trailing %d bytes (not a whole number of "
                         "records)" % (path, len(body) % RECORD_SIZE))
    if n == 0:
        raise SystemExit("%s: no records" % path)
    rec = np.frombuffer(body, dtype=np.uint8).reshape(n, RECORD_SIZE)
    inputs = rec[:, :INPUT_SIZE].astype(np.float32)
    seat = rec[:, INPUT_SIZE]
    count = rec[:, INPUT_SIZE + 1].astype(np.int32)
    teacher = rec[:, INPUT_SIZE + 2].astype(np.int32)
    mv = rec[:, INPUT_SIZE + 3:].reshape(n, MOVE_COUNT, 3)
    moves = mv[:, :, 0].astype(np.int32)
    scores = (mv[:, :, 1].astype(np.int16)
              | (mv[:, :, 2].astype(np.int16) << 8)).astype(np.float32)
    if (count <= 0).any():
        raise SystemExit("%s: a row has count == 0" % path)
    if source not in (0, 1):
        raise SystemExit("%s: unknown dataset source %d" % (path, source))
    return inputs, seat, count, teacher, moves, scores, source


def game_ids(inputs):
    """Group rows into games: a new game starts at turn == 1 && tokensUsed
    == 0 (exact — see the module docstring). Returns an int array of
    game indices per row."""
    def field(base):
        v = np.zeros(inputs.shape[0], dtype=np.int32)
        for k in range(4):
            v += inputs[:, base + k].astype(np.int32) << k
        return v
    start = (field(SLOT_TURN) == 1) & (field(SLOT_TOKENS_USED) == 0)
    if not start[0]:
        raise SystemExit("dataset does not start at a game boundary "
                         "(corrupt or misaligned?)")
    return np.cumsum(start) - 1  # 0-based game id per row


class PolicyNet(torch.nn.Module):
    """Variant A: 128 -> 32 (tanh) -> 74 logits. Int8-export friendly:
    tanh activations are bounded in [-1, 1]."""

    def __init__(self):
        super().__init__()
        self.fc1 = torch.nn.Linear(INPUT_SIZE, HIDDEN)
        self.fc2 = torch.nn.Linear(HIDDEN, MOVE_COUNT)

    def forward(self, x):
        return self.fc2(torch.tanh(self.fc1(x)))


def masked_soft_ce(logits, targets, mask):
    """Soft-label CE over the legal set only: illegal logits are pushed to
    a large negative constant so the log-softmax normaliser (and the loss)
    sees exactly the legal moves. targets are already normalised
    probabilities with 0 on illegal slots."""
    neg = logits.new_tensor(-1e9)
    logits = torch.where(mask, logits, neg)
    logp = torch.log_softmax(logits, dim=1)
    return -(targets * logp).sum(dim=1).mean()


def evaluate(model, inputs, targets, mask, teacher, count, device, batch):
    """Validation top-1 agreement with the teacher argmax and top-3
    coverage, restricted to the legal moves of each row."""
    model.eval()
    top1 = top3 = rows = 0
    with torch.no_grad():
        for i in range(0, inputs.shape[0], batch):
            x = inputs[i:i + batch].to(device)
            logits = model(x).float()
            neg = logits.new_tensor(-1e9)
            m = mask[i:i + batch]
            logits = torch.where(m, logits, neg)
            order = logits.argsort(dim=1, descending=True)
            t = teacher[i:i + batch]
            rank = (order == t[:, None]).nonzero()[:, 1]
            top1 += int((rank < 1).sum())
            top3 += int((rank < 3).sum())
            rows += x.shape[0]
    model.train()
    return top1 / rows, top3 / rows


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("dataset", help="nn_data binary dataset (.bin)")
    ap.add_argument("--out", default=None,
                    help="checkpoint path (default: DATASET with .pt)")
    ap.add_argument("--epochs", type=int, default=30)
    ap.add_argument("--batch", type=int, default=256)
    ap.add_argument("--lr", type=float, default=1e-3)
    ap.add_argument("--holdout", type=float, default=0.1,
                    help="fraction of GAMES held out for validation")
    ap.add_argument("--temperature", type=float, default=1.0,
                    help="softmax temperature on the teacher scores")
    ap.add_argument("--seed", type=int, default=1234)
    args = ap.parse_args()
    out_path = args.out or (os.path.splitext(args.dataset)[0] + ".pt")

    torch.manual_seed(args.seed)
    np.random.seed(args.seed)
    device = torch.device("cuda" if torch.cuda.is_available() else "cpu")

    inputs, seat, count, teacher, moves, scores, source = \
        load_dataset(args.dataset)
    print("dataset source: %s" % ("expert (NN plays, teacher labels)"
                                   if source == 1 else "teacher self-play"))
    n = inputs.shape[0]
    gid = game_ids(inputs)
    n_games = int(gid[-1]) + 1

    # Whole-game holdout: shuffle game ids, keep `holdout` of them for
    # validation. Never states — every row of a game stays together.
    rng = np.random.default_rng(args.seed)
    perm = rng.permutation(n_games)
    n_val_games = max(1, int(round(args.holdout * n_games)))
    val_games = set(perm[:n_val_games].tolist())
    is_val = np.fromiter((g in val_games for g in gid), dtype=bool, count=n)
    tr = ~is_val
    print("rows=%d games=%d (train %d rows/%d games, val %d rows/%d games)"
          % (n, n_games, int(tr.sum()), n_games - len(val_games),
             int(is_val.sum()), len(val_games)))

    # Legal mask: slots below count are the legal moves (unused slots hold
    # 0xFF / score 0 in the record; the count bound is authoritative).
    mask = np.zeros((n, MOVE_COUNT), dtype=bool)
    for i in range(n):
        mask[i, :count[i]] = True
    mask_t = torch.from_numpy(mask).to(device)

    # Targets: softmax over the legal set of the SEAT-ORIENTED scores
    # (Mr Jack maximises his stored score, the Investigator minimises it).
    sign = np.where(seat == 1, 1.0, -1.0)
    utility = scores * sign[:, None]
    big = np.where(mask, utility, -np.inf)
    big -= big.max(axis=1, keepdims=True)
    w = np.exp(big / args.temperature)
    w *= mask
    w /= w.sum(axis=1, keepdims=True)
    targets_t = torch.from_numpy(w.astype(np.float32)).to(device)

    net = PolicyNet().to(device)
    opt = torch.optim.Adam(net.parameters(), lr=args.lr)
    X = torch.from_numpy(inputs).to(device)
    teacher_t = torch.from_numpy(teacher).to(device)

    for epoch in range(1, args.epochs + 1):
        perm = torch.from_numpy(
            rng.permutation(np.nonzero(tr)[0])).to(device)
        tot = cnt = 0.0
        net.train()
        for i in range(0, perm.shape[0], args.batch):
            idx = perm[i:i + args.batch]
            opt.zero_grad()
            loss = masked_soft_ce(net(X[idx]), targets_t[idx], mask_t[idx])
            loss.backward()
            opt.step()
            tot += loss.detach().item() * idx.shape[0]
            cnt += idx.shape[0]
        v1, v3 = evaluate(net, X, targets_t, mask_t, teacher_t, count,
                          device, args.batch * 4)
        print("epoch %3d  train_loss %.4f  val_top1 %.3f  val_top3 %.3f"
              % (epoch, tot / cnt, v1, v3))

    v1, v3 = evaluate(net, X, targets_t, mask_t, teacher_t, count, device,
                      args.batch * 4)
    n_params = sum(p.numel() for p in net.parameters())
    print("final: val_top1=%.3f val_top3=%.3f params=%d (int8 budget "
          "~6570 B incl. biases/scales)" % (v1, v3, n_params))

    # Checkpoint for step 5: host floats (float32 CPU state_dict) plus the
    # metadata the quantiser/export needs.
    torch.save({
        "state_dict": {k: v.detach().cpu() for k, v in net.state_dict().items()},
        "arch": {"input": INPUT_SIZE, "hidden": HIDDEN,
                 "output": MOVE_COUNT, "activation": "tanh"},
        "dataset": {"path": os.path.abspath(args.dataset),
                    "version": DATASET_VERSION, "rows": n, "games": n_games,
                    "source": source},
        "hyper": {"epochs": args.epochs, "batch": args.batch,
                  "lr": args.lr, "holdout": args.holdout,
                  "temperature": args.temperature, "seed": args.seed},
        "metrics": {"val_top1": v1, "val_top3": v3},
        "torch_version": torch.__version__,
    }, out_path)
    print("checkpoint -> %s" % out_path)


if __name__ == "__main__":
    main()