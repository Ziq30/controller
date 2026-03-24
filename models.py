from machine import Pin, PWM, ADC, I2C
import time

class LEDManager:
    """Manages visual feedback including blinking patterns for pairing/low battery."""
    def __init__(self, bt_pin, charge_pin):
        self.bt_led = Pin(bt_pin, Pin.OUT)
        self.charge_led = Pin(charge_pin, Pin.OUT)
        
        # Separate timers for different blink patterns
        self._last_bt_toggle = time.ticks_ms()
        self._last_charge_toggle = time.ticks_ms()
        
        self._bt_state = False
        self._charge_state = False

    def set_bt(self, value):
        self.bt_led.value(value)

    def set_charge(self, value):
        self.charge_led.value(value)

    def blink_bt(self, interval_ms=500):
        """Non-blocking blink for Bluetooth pairing mode (#00aaff)."""
        if time.ticks_diff(time.ticks_ms(), self._last_bt_toggle) > interval_ms:
            self._bt_state = not self._bt_state
            self.bt_led.value(self._bt_state)
            self._last_bt_toggle = time.ticks_ms()

    def blink_low_battery(self, interval_ms=250):
        """Rapid non-blocking blink for low battery warning."""
        if time.ticks_diff(time.ticks_ms(), self._last_charge_toggle) > interval_ms:
            self._charge_state = not self._charge_state
            self.charge_led.value(self._charge_state)
            self._last_charge_toggle = time.ticks_ms()

class PowerManager:
    """Handles Soft-Power logic and the Power Button state."""
    def __init__(self, pin_num):
        self.button = Pin(pin_num, Pin.IN, Pin.PULL_UP)
        self.system_on = True

    def is_pressed(self):
        return not self.button.value()

    def check_shutdown_request(self):
        """Returns True if the button is held for more than 2 seconds."""
        if self.is_pressed():
            start = time.ticks_ms()
            while self.is_pressed():
                if time.ticks_diff(time.ticks_ms(), start) > 2000:
                    return True
                time.sleep_ms(10)
        return False

class FeedbackSystem:
    """Handles dual haptic (vibration) motors."""
    def __init__(self, vibe_l_pin, vibe_r_pin):
        self.vibe_l = PWM(Pin(vibe_l_pin))
        self.vibe_r = PWM(Pin(vibe_r_pin))
        for v in [self.vibe_l, self.vibe_r]:
            v.freq(1000)
            v.duty(0)

    def pulse(self, side="both", duration_ms=100, intensity=512):
        if side in ["left", "both"]: self.vibe_l.duty(intensity)
        if side in ["right", "both"]: self.vibe_r.duty(intensity)
        time.sleep_ms(duration_ms)
        self.vibe_l.duty(0)
        self.vibe_r.duty(0)

class BackButtons:
    """Manages the 4 physical tactical buttons (L1, L2, R1, R2)."""
    def __init__(self, pin_list):
        self.buttons = [Pin(p, Pin.IN, Pin.PULL_UP) for p in pin_list]

    def get_states(self):
        return [not b.value() for b in self.buttons]

class TouchScreen:
    """Handles I2C communication for capacitive touch coordinates."""
    def __init__(self, scl_pin, sda_pin, addr=0x5D):
        self.i2c = I2C(0, scl=Pin(scl_pin), sda=Pin(sda_pin))
        self.addr = addr

    def get_touch(self):
        try:
            data = self.i2c.readfrom_mem(self.addr, 0x814E, 1)
            if data[0] & 0x0F > 0:
                raw = self.i2c.readfrom_mem(self.addr, 0x8150, 4)
                x = raw[0] | (raw[1] << 8)
                y = raw[2] | (raw[3] << 8)
                return (x, y)
        except:
            return None
        return None

class BatteryManager:
    """Monitors battery voltage and calculates percentage."""
    def __init__(self, vbat_pin, charging_pin):
        self.vbat = ADC(Pin(vbat_pin))
        self.vbat.atten(ADC.ATTN_11DB)
        self.charge_sense = Pin(charging_pin, Pin.IN)

    def is_charging(self):
        return self.charge_sense.value() == 1

    def get_percentage(self):
        """Converts raw ADC (0-4095) to percentage (0-100)."""
        # Calibration: 4.2V (Full) is roughly 2600-2800 after divider
        # 3.3V (Empty) is roughly 2000-2100.
        raw = self.vbat.read()
        percentage = int((raw - 2100) * 100 / (2800 - 2100))
        return max(0, min(100, percentage))