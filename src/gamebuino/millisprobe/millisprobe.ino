// millisprobe — minimal timer probe for the GBUC host harness (hostview).
//
// Logs millis() every loop iteration together with the RAW wiring.c counter
// (timer0_millis, extern "C"), the library frame counter and the timer0
// hardware state, so a serial trace shows whether a non-monotonic millis()
// comes from the ISR/update side (the raw counter jumps) or the read path
// (raw smooth, millis() jumps — a torn read inside the cli() window).
//
// Build: arduino-cli compile --fqbn arduino:avr:uno --build-path <dir> .
// Run:   hostview build/gbuc_libretro.so <hex> 4096 <outdir> 1
//        sed -n 's/.*usart tx: //p' <stderr log>  ->  analyse T= monotonicity.
#include <Gamebuino.h>

Gamebuino gb;

// wiring.c's counter (volatile unsigned long timer0_millis, non-static).
extern "C" volatile unsigned long timer0_millis;

void setup() {
    gb.begin();
    Serial.begin(9600);
    Serial.println("PROBE begin");
}

void loop() {
    gb.update();
    unsigned long m = millis();
    Serial.print("T=");
    Serial.print(m);
    Serial.print(" raw=");
    Serial.print((unsigned long)timer0_millis);
    Serial.print(" f=");
    Serial.print(gb.frameCount);
    Serial.print(" t0=");
    Serial.print(TCNT0);
    Serial.print(" ifr=");
    Serial.println(TIFR0, HEX);
}