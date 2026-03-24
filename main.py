import time
import config
from models import LEDManager, PowerManager, FeedbackSystem, BackButtons, TouchScreen, BatteryManager
from controller import ProController

def main():
    # 1. Initialize Hardware Components from Config (Models)
    leds = LEDManager(config.LED_BLUETOOTH_PIN, config.LED_CHARGING_PIN)
    pwr = PowerManager(config.POWER_BUTTON_PIN)
    feedback = FeedbackSystem(config.VIBE_LEFT_PIN, config.VIBE_RIGHT_PIN)
    
    buttons = BackButtons(config.BACK_BUTTON_PINS)
    touch = TouchScreen(config.I2C_SCL, config.I2C_SDA, config.TOUCH_ADDR)
    battery = BatteryManager(config.BATTERY_ADC_PIN, config.CHARGING_SENSE_PIN)

    # 2. Initialize the Controller Logic (The "Brain")
    controller = ProController(buttons, feedback, touch)

    print("P3 Controller Initialized. Standby...")

    while True:
        # A. Check for Power Toggle (2-second hold)
        if pwr.check_shutdown_request():
            pwr.system_on = not pwr.system_on
            if pwr.system_on:
                print("Powering ON")
                feedback.pulse(side="both", duration_ms=200)
            else:
                print("Powering OFF")
                feedback.pulse(side="left", duration_ms=500) # Shutdown haptic
                leds.set_bt(0)
                leds.set_charge(0)

        # B. Logic while the Controller is ON
        if pwr.system_on:
            # Update Battery/Charging Status visuals
            battery_pct = battery.get_percentage()
            
            if battery.is_charging():
                leds.set_charge(True) # Solid red when charging
            elif battery_pct < 15:
                leds.blink_low_battery(interval_ms=200) # Rapid blink warning
            else:
                leds.set_charge(False)

            # Handle Inputs and get the resulting command
            command = controller.handle_input()
            if command:
                print(f"Executing: {command}")
                # Haptic response for action confirmation
                feedback.pulse(side="right", duration_ms=50, intensity=400)

        # C. Logic while the Controller is OFF (Charging Only)
        else:
            if battery.is_charging():
                leds.set_charge(True)
            else:
                leds.set_charge(False)

        # Main loop timing (approx 50Hz)
        time.sleep_ms(20)

if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("Forced termination. Saving state...")