"""
Hardware Configuration for  Buttonless Controller (Dual Haptics)
Target: ESP32
"""

# --- I2C Display/Touch Pins ---
I2C_SDA = 21
I2C_SCL = 22
TOUCH_ADDR = 0x5D

# --- Physical Back Buttons ---
BACK_BUTTON_PINS = [13, 12, 14, 27]

# --- Feedback System (Dual Motors) ---
VIBE_LEFT_PIN = 18
VIBE_RIGHT_PIN = 17  # Added a second pin for the right motor
LED_BLUETOOTH_PIN = 5   # Vibrant Blue (#00aaff)
LED_CHARGING_PIN = 19   # Red/Orange Status

# --- Power & Battery ---
BATTERY_ADC_PIN = 33    
CHARGING_SENSE_PIN = 32 

# --- Power Management ---
POWER_BUTTON_PIN = 4


# --- Thresholds & Settings ---
TOUCH_THRESHOLD = 50     
VIBE_STRENGTH_DEFAULT = 512