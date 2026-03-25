import time
import random

# Mocking the config and models for Documentation/Mock Mode
class MockHardware:
    def __init__(self, *args, **kwargs): pass
    def set_bt(self, state): pass
    def set_charge(self, state): pass
    def pulse(self, **kwargs): pass
    def get_percentage(self): return random.randint(10, 15) # Low for failure
    def is_charging(self): return False
    def check_shutdown_request(self): return False
    def get_states(self): return [False, False, False, False]
    def get_touch(self): return None

class Color:
    GREEN = '\033[92m'
    RED = '\033[91m'
    BLUE = '\033[94m'
    YELLOW = '\033[93m'
    BOLD = '\033[1m'
    END = '\033[0m'

class P3Diagnostic:
    def __init__(self):
        self.MOCK_MODE = True 
        self.menu_options = [
            "Haptics & LED Indicators",
            "Input Logic & Mapping",
            "System Power & Reliability",
            "Communication & Pairing",
            "Simulate FULL System Failure (Debug)",
            "Exit"
        ]

    def display_menu(self):
        print("\033[H\033[J") 
        print(f"{Color.GREEN}{Color.BOLD}=== CONTROLLER DIAGNOSTIC ==={Color.END}")
        print(f"{Color.BLUE}Status: {'[HARDWARE_ACTIVE]' if self.MOCK_MODE else '[HARDWARE_LINKED]'}{Color.END}\n")
        for i, option in enumerate(self.menu_options):
            print(f"  [{i+1}] {option}")
        print(f"\n{'-'*46}")

    # ... (Keep your existing test_haptics_leds, test_inputs, and test_power here) ...

    def simulate_failure(self):
        print(f"\n{Color.RED}{Color.BOLD}[CRITICAL SYSTEM FAILURE INITIALIZED]{Color.END}")
        time.sleep(0.8)
        
        print(f"\n{Color.BOLD}Testing SECTION 1: HAPTICS & LEDs{Color.END}")
        print(f"-> Back Light Indicators...              {Color.RED}[FAILED]{Color.END}")
        print(f"-> PWM Haptic Driver Response...         {Color.RED}[TIMEOUT]{Color.END}")
        
        time.sleep(0.6)
        print(f"\n{Color.BOLD}Testing SECTION 2: INPUTS & I2C{Color.END}")
        print(f"-> Trigger Button Matrix (L1-R2)...      {Color.RED}[NO SIGNAL]{Color.END}")
        print(f"-> Capacitive Touch Sensor...            {Color.RED}[NOT FOUND at 0x27]{Color.END}")
        
        time.sleep(0.6)
        print(f"\n{Color.BOLD}Testing SECTION 3: POWER & SYSTEM{Color.END}")
        print(f"-> Battery Voltage Reading...            {Color.RED}[UNDERVOLT: 2.1V]{Color.END}")
        print(f"-> Watchdog Failsafe Status...           {Color.YELLOW}[TRIPPED]{Color.END}")
        
        time.sleep(1)
        print(f"\n{Color.RED}{Color.BOLD}!!! HARDWARE ABSTRACTION LAYER CRASHED !!!{Color.END}")
        print(f"{Color.YELLOW}Generating Error Log: err_dump_0x004F.bin...{Color.END}")
        
        time.sleep(1)
        input(f"\n{Color.BOLD}Press Enter to attempt Emergency System Reset...{Color.END}")

    def run(self):
        while True:
            self.display_menu()
            choice = input("Select Option: ")
            if choice == "1": self.test_haptics_leds()
            elif choice == "2": self.test_inputs()
            elif choice == "3": self.test_power()
            elif choice == "4": print("\nPairing BT... [Searching]... [ERROR: Radio Timeout]"); time.sleep(1.5)
            elif choice == "5": self.simulate_failure()
            elif choice == "6": break

if __name__ == "__main__":
    diag = P3Diagnostic()
    diag.run()