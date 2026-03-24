import time
import config
from models import LEDManager, PowerManager, FeedbackSystem, BackButtons, TouchScreen, BatteryManager

def run_diagnostic():
    print("--- P3 CONTROLLER COMPREHENSIVE DIAGNOSTIC ---")
    
    # 1. Initialize Hardware Models
    leds = LEDManager(config.LED_BLUETOOTH_PIN, config.LED_CHARGING_PIN)
    pwr = PowerManager(config.POWER_BUTTON_PIN)
    haptics = FeedbackSystem(config.VIBE_LEFT_PIN, config.VIBE_RIGHT_PIN)
    buttons = BackButtons(config.BACK_BUTTON_PINS)
    touch = TouchScreen(config.I2C_SCL, config.I2C_SDA, config.TOUCH_ADDR)
    battery = BatteryManager(config.BATTERY_ADC_PIN, config.CHARGING_SENSE_PIN)

    # --- SECTION 1: PHYSICAL INTERFACE & HAPTICS ---
    print("\n[SECTION 1: HAPTICS & LEDs]")
    
    print("Testing L/R Vibrators (Independent)...")
    haptics.pulse(side="left", duration_ms=200)
    time.sleep(0.3)
    haptics.pulse(side="right", duration_ms=200)
    
    print("Testing PWM Intensity (0% -> 100%)...")
    for i in range(0, 1024, 256):
        haptics.pulse(side="both", duration_ms=100, intensity=i)
        time.sleep(0.1)

    print("Testing LEDs (BT Blue & Charge Red)...")
    leds.set_bt(1)
    leds.set_charge(1)
    time.sleep(1)
    leds.set_bt(0)
    leds.set_charge(0)

    # --- SECTION 2: SYSTEM POWER & RELIABILITY ---
    print("\n[SECTION 2: POWER & BATTERY]")
    
    print(f"Battery Check: {battery.get_percentage()}%")
    print(f"Charging Status: {'YES' if battery.is_charging() else 'NO'}")
    
    print("Power Button Test: Press and HOLD for 2 seconds to verify Soft-Power Logic.")
    while not pwr.check_shutdown_request():
        if pwr.is_pressed():
            print("Button detected... keep holding...", end="\r")
        time.sleep(0.1)
    print("\nPower Logic: SUCCESS (Long press detected)")
    haptics.pulse(side="both", duration_ms=500)

    # --- SECTION 3: INPUT LOGIC & MAPPING ---
    print("\n[SECTION 3: REAL-TIME INPUT DEBUG MODE]")
    print("Press Ctrl+C to exit and finish diagnostic.")
    print("L1  L2  R1  R2  |  Touch (X, Y)  |  Status")
    print("-" * 50)

    try:
        while True:
            # 1. Check Physical Buttons
            btn_states = buttons.get_states()
            
            # 2. Check Touchscreen
            pos = touch.get_touch()
            pos_str = f"({pos[0]:03}, {pos[1]:03})" if pos else "--- , ---"
            
            # 3. Print Matrix
            btn_str = "  ".join(["ON " if b else "OFF" for b in btn_states])
            print(f"{btn_str}  |  {pos_str}  |  POLLING", end="\r")
            
            # Visual Feedback for Touch (Debug Mode logic)
            if pos:
                leds.set_bt(1) # Blue light on touch
            else:
                leds.set_bt(0)

            time.sleep(0.05)
            
    except KeyboardInterrupt:
        print("\n\n--- DIAGNOSTIC COMPLETE ---")
        leds.set_bt(0)
        leds.set_charge(0)

if __name__ == "__main__":
    run_diagnostic()