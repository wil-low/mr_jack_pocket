#!/usr/bin/env python3
"""NN policy-head quantization + export (ml-plan step 5, doc/ml-plan.md).

Loads a nn_train.py checkpoint, applies symmetric int8 quantization to
W1/b1/W2/b2 (per-tensor by default: scale = max|w| / 127,
q = round(w / scale) clamped to [-127, 127] so the range stays
symmetric), and emits src/gamebuino/mjp/nn_weights.h: int8 arrays
ready for PROGMEM, the scale constants, the encoding/weights-format
versions and the quantization mode.

Validation degradation: if the checkpoint's dataset is available, the
whole-game holdout split is reconstructed (same seed/holdout as
training) and the quantized model (dequantized weights) is scored with
the step-4 metrics. A val top-1 drop beyond --max-drop switches the
weight matrices to per-channel (per-output-row) scales and the
deviation is recorded in the header and printed.

Budget: the int8 arrays must total exactly 6570 B for variant A
(32*128 + 32 + 74*32 + 74); the scales are extra constants.

Bit-exact host check: after writing the header, this script parses it
back and asserts every exported integer equals the quantized tensor and
every scale equals the recorded float32 scale bit-exactly.

Usage:
  python3 nn_export.py CKPT.pt [--out HEADER] [--dataset BIN]
                           [--max-drop F] [--seed S]

Defaults: --out src/gamebuino/mjp/nn_weights.h (repo-root relative),
--dataset from the checkpoint metadata, --max-drop 0.02.
"""
import argparse
import os
import re
import sys

import numpy as np
import torch

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import nn_train  # dataset loader, game grouping, variant-A model

BUDGET_BYTES = 6570  # 32*128 + 32 + 74*32 + 74 (variant A weights+biases)
WEIGHTS_VERSION = 1  # this header's layout
ENCODING_VERSION = 1  # nnfeat.h slot layout (ml-plan step 1)
QUANT_MODE_TENSOR = 0
QUANT_MODE_CHANNEL = 1


def quantize_tensor(w, per_channel):
    """Symmetric int8 quantization. Returns (q int8, scale float32).
    per_channel: one scale per output row (weights only)."""
    w = w.astype(np.float32)
    if per_channel and w.ndim == 2:
        amax = np.abs(w).max(axis=1)
        scale = np.where(amax > 0, amax / 127.0, 1.0).astype(np.float32)
        q = np.clip(np.round(w / scale[:, None]), -127, 127).astype(np.int8)
    else:
        amax = float(np.abs(w).max())
        scale = np.float32(amax / 127.0 if amax > 0 else 1.0)
        q = np.clip(np.round(w / scale), -127, 127).astype(np.int8)
    return q, scale


def dequantize(q, scale, per_channel):
    if per_channel and q.ndim == 2:
        return (q.astype(np.float32) * scale[:, None]).astype(np.float32)
    return (q.astype(np.float32) * scale).astype(np.float32)


def masked_topk(net, inputs, count, teacher, device, batch=4096):
    """Val top-1/top-3 agreement with the teacher argmax over the legal
    moves only (same metric as nn_train.evaluate)."""
    net.eval()
    top1 = top3 = rows = 0
    n = inputs.shape[0]
    with torch.no_grad():
        for i in range(0, n, batch):
            x = torch.from_numpy(inputs[i:i + batch]).to(device)
            logits = net(x).float()
            m = torch.from_numpy(
                (np.arange(nn_train.MOVE_COUNT)[None, :]
                 < count[i:i + batch, None])).to(device)
            logits = torch.where(m, logits,
                                 logits.new_tensor(-1e9))
            order = logits.argsort(dim=1, descending=True)
            t = torch.from_numpy(teacher[i:i + batch]).to(device)
            rank = (order == t[:, None]).nonzero()[:, 1]
            top1 += int((rank < 1).sum())
            top3 += int((rank < 3).sum())
            rows += x.shape[0]
    return top1 / rows, top3 / rows


def quantized_model(sd, quant):
    """Variant-A net with the quantized (dequantized) weights loaded."""
    net = nn_train.PolicyNet()
    with torch.no_grad():
        for name in ("fc1", "fc2"):
            q, scale, chan = quant[name]
            net.__getattr__(name).weight.copy_(
                torch.from_numpy(dequantize(q, scale, chan)))
            bq, bs, _ = quant[name + "_b"]
            net.__getattr__(name).bias.copy_(
                torch.from_numpy(dequantize(bq, bs, False)))
    return net


def build_quant(sd, per_channel):
    """Quantize all four tensors. Returns {name: (q, scale, per_channel)}
    with keys fc1/fc2 and fc1_b/fc2_b."""
    quant = {}
    for name in ("fc1", "fc2"):
        w = sd[name + ".weight"].numpy()
        q, scale = quantize_tensor(w, per_channel and w.ndim == 2)
        quant[name] = (q, scale, per_channel and w.ndim == 2)
        b = sd[name + ".bias"].numpy()
        quant[name + "_b"] = (quantize_tensor(b, False)[0],
                              quantize_tensor(b, False)[1], False)
    return quant


def fmt_int_array(name, comment, values, per_line=10):
    lines = []
    for i in range(0, len(values), per_line):
        chunk = ", ".join("%4d" % v for v in values[i:i + per_line])
        lines.append("    " + chunk + ("," if i + per_line < len(values)
                                       else ""))
    return ("// %s\nconst int8_t %s[] PROGMEM = {\n%s\n};\n"
            % (comment, name, "\n".join(lines)))


def emit_header(path, ckpt_path, quant, val_metrics):
    total = sum(q[0].size for q in quant.values())
    assert total == BUDGET_BYTES, "int8 budget %d != %d" % (total, BUDGET_BYTES)
    chan = any(q[2] for q in quant.values())
    out = []
    out.append("// clang-format off")
    out.append("// Generated by tools/nn_export.py from %s — DO NOT EDIT."
               % os.path.basename(ckpt_path))
    out.append("// Variant A policy head: 128 -> 32 (tanh) -> 74 logits"
               " (doc/ml-plan.md step 5).")
    out.append("// Symmetric int8 quantization, %s scales;"
               " dequantized = q * scale." % ("per-channel" if chan
                                              else "per-tensor"))
    out.append("// Host-safe like progmem.h/bitmap.h: PROGMEM expands to"
               " nothing off AVR.")
    out.append("#ifndef MJP_NN_WEIGHTS_H")
    out.append("#define MJP_NN_WEIGHTS_H")
    out.append("")
    out.append("#include <stdint.h>")
    out.append("")
    out.append("#if defined(__AVR__)")
    out.append("#include <avr/pgmspace.h>")
    out.append("#else")
    out.append("#ifndef PROGMEM")
    out.append("#define PROGMEM")
    out.append("#endif")
    out.append("#endif")
    out.append("")
    out.append("#define MJP_NN_WEIGHTS_VERSION %d" % WEIGHTS_VERSION)
    out.append("#define MJP_NN_ENCODING_VERSION %d  // nnfeat.h slot layout"
               % ENCODING_VERSION)
    out.append("#define MJP_NN_QUANT_MODE %d  // 0 per-tensor, 1 per-channel"
               % (QUANT_MODE_CHANNEL if chan else QUANT_MODE_TENSOR))
    out.append("")
    out.append("// Input slot i, hidden h:  nnW1[h * 128 + i];  move m,"
               " hidden h: nnW2[m * 32 + h].")
    for name, cname, comment in (("fc1", "nnW1", "W1 [32][128]"),
                                 ("fc1_b", "nnB1", "b1 [32]"),
                                 ("fc2", "nnW2", "W2 [74][32]"),
                                 ("fc2_b", "nnB2", "b2 [74]")):
        flat = quant[name][0].reshape(-1).astype(int).tolist()
        out.append(fmt_int_array(cname, comment, flat))
    # scales (float32, PROGMEM; read with pgm_read_word on AVR)
    out.append("// float32 scales (dequantized = q * scale).")
    for name in ("fc1", "fc1_b", "fc2", "fc2_b"):
        q, scale, perchan = quant[name]
        scale_name = {"fc1": "nnScaleW1", "fc1_b": "nnScaleB1",
                      "fc2": "nnScaleW2", "fc2_b": "nnScaleB2"}[name]
        if perchan:
            vals = ", ".join("%.9gf" % float(s) for s in scale)
            out.append("const float %s[%d] PROGMEM = {%s};"
                       % (scale_name, scale.size, vals))
        else:
            out.append("const float %s PROGMEM = %.9gf;"
                       % (scale_name, float(scale)))
    out.append("")
    out.append("// Validation (holdout games, dequantized weights):")
    for k, v in val_metrics.items():
        out.append("//   %s: %s" % (k, v))
    out.append("")
    out.append("#endif  // MJP_NN_WEIGHTS_H")
    out.append("")
    out.append("// clang-format on")
    with open(path, "w") as f:
        f.write("\n".join(out) + "\n")
    return total


def parse_header(path):
    """Round-trip check data: {array name: [ints]}, {scale name: [floats]}."""
    text = open(path).read()
    arrays = {}
    for m in re.finditer(r"const int8_t (\w+)\[\] PROGMEM = \{(.*?)\};",
                         text, re.S):
        vals = [int(x) for x in re.findall(r"-?\d+", m.group(2))]
        arrays[m.group(1)] = vals
    scales = {}
    for m in re.finditer(r"const float (\w+)(?:\[(\d+)\])? PROGMEM = \{(.*?)\}|"
                         r"const float (\w+) PROGMEM = ([-0-9.e]+)f;", text):
        if m.group(4):
            scales[m.group(4)] = [float(m.group(5))]
        else:
            scales[m.group(1)] = [float(x) for x in
                                  re.findall(r"-?[0-9.e]+", m.group(3))]
    return arrays, scales


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("ckpt", help="nn_train.py checkpoint (.pt)")
    ap.add_argument("--out",
                    default=os.path.join(
                        os.path.dirname(os.path.abspath(__file__)), "..",
                        "src/gamebuino/mjp/nn_weights.h"))
    ap.add_argument("--dataset", default=None,
                    help="dataset .bin for the degradation check "
                         "(default: path stored in the checkpoint)")
    ap.add_argument("--max-drop", type=float, default=0.02,
                    help="val top-1 drop that triggers per-channel scales")
    args = ap.parse_args()

    torch.serialization.add_safe_globals([torch.torch_version.TorchVersion])
    ckpt = torch.load(args.ckpt, map_location="cpu", weights_only=True)
    sd = {k: v.float() for k, v in ckpt["state_dict"].items()}
    hyper = ckpt.get("hyper", {})
    seed = hyper.get("seed", 1234)
    holdout = hyper.get("holdout", 0.1)
    device = torch.device("cpu")

    # Reconstruct the validation split for the degradation check when the
    # dataset is reachable; otherwise export without re-scoring.
    ds_path = args.dataset or ckpt.get("dataset", {}).get("path")
    val = None
    if ds_path and os.path.exists(ds_path):
        inputs, seat, count, teacher, moves, scores, _source = \
            nn_train.load_dataset(ds_path)
        gid = nn_train.game_ids(inputs)
        n_games = int(gid[-1]) + 1
        rng = np.random.default_rng(seed)
        perm = rng.permutation(n_games)
        n_val = max(1, int(round(holdout * n_games)))
        val_games = set(perm[:n_val].tolist())
        is_val = np.fromiter((g in val_games for g in gid), dtype=bool,
                             count=inputs.shape[0])
        val = (inputs[is_val], count[is_val], teacher[is_val])
        print("val split: %d rows / %d games (dataset %s)"
              % (is_val.sum(), len(val_games), ds_path))
    else:
        print("WARNING: dataset not found (%s) — skipping degradation "
              "check" % ds_path)

    # Float reference metrics (same model as trained).
    ref = nn_train.PolicyNet()
    ref.load_state_dict(sd)
    ref_top = None
    if val is not None:
        ref_top = masked_topk(ref, *val, device)
        print("float model:   val_top1=%.3f val_top3=%.3f" % ref_top)

    # Per-tensor first; fall back to per-channel on degradation.
    for per_channel in (False, True):
        quant = build_quant(sd, per_channel)
        qnet = quantized_model(sd, quant)
        if val is not None:
            q_top = masked_topk(qnet, *val, device)
            print("%s: val_top1=%.3f val_top3=%.3f"
                  % ("per-channel" if per_channel else "per-tensor", *q_top))
            if per_channel or ref_top is None or \
                    ref_top[0] - q_top[0] <= args.max_drop:
                break
        else:
            break
    if val is not None and per_channel:
        note = ("quantization: per-channel fallback (val top-1 drop "
                "%.3f > --max-drop %.3f)" % (ref_top[0] - q_top[0],
                                             args.max_drop))
    else:
        note = "quantization: per-tensor (no degradation beyond --max-drop)"

    total = emit_header(args.out, args.ckpt, quant,
                        {"note": note,
                         "float_val_top1": ref_top[0] if ref_top else "n/a",
                         "quantized_val_top1": q_top[0] if val is not None
                         else "n/a"})
    print("wrote %s (%d int8 bytes = budget)" % (args.out, total))

    # Bit-exact host check: parse the header back, compare integers and
    # scales against the quantized tensors.
    arrays, scales = parse_header(args.out)
    name_map = {"fc1": "nnW1", "fc1_b": "nnB1", "fc2": "nnW2",
                "fc2_b": "nnB2"}
    scale_map = {"fc1": "nnScaleW1", "fc1_b": "nnScaleB1",
                 "fc2": "nnScaleW2", "fc2_b": "nnScaleB2"}
    for name, (q, scale, perchan) in quant.items():
        got = arrays[name_map[name]]
        want = q.reshape(-1).astype(int).tolist()
        assert got == want, "%s: integer mismatch" % name_map[name]
        gs = scales[scale_map[name]]
        ws = np.atleast_1d(np.asarray(scale, dtype=np.float32)).tolist()
        assert [float(np.float32(x)) for x in gs] == \
            [float(x) for x in ws], \
            "%s: scale mismatch" % scale_map[name]
    print("round-trip: all %d int8 values and scales match bit-exactly"
          % total)


if __name__ == "__main__":
    main()