// Bare millis probe — no Gamebuino library, no timer1, no buzzer ISR.
extern "C" volatile unsigned long timer0_millis;
void setup() { Serial.begin(9600); Serial.println("BARE begin"); }
void loop() {
    unsigned long m = millis();
    Serial.print("T="); Serial.print(m);
    Serial.print(" raw="); Serial.print((unsigned long)timer0_millis);
    Serial.print(" t0="); Serial.print(TCNT0);
    Serial.print(" ifr="); Serial.println(TIFR0, HEX);
}
