#include "usb/usb_host.h"
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>
#include <NimBLECharacteristic.h>
#include <math.h>

// ================================================================
//  SCREEN & TOUCH PANEL
// ================================================================

#define TOUCH_RAW_W 1064
#define TOUCH_RAW_H 600
#define SCREEN_W 800
#define SCREEN_H 495
#define LED_PIN 48

// ================================================================
//  JOYSTICK POSITIONS  ← Edit these to move the joysticks
//
//  Each joystick is a virtual circle on screen.
//  ANCHOR_X / ANCHOR_Y  = centre of the joystick circle (pixels)
//  RADIUS               = how far your finger can move from centre
//  DEADZONE             = inner radius where no input fires (pixels)
// ================================================================

// Left joystick  (WASD)
#define LEFT_JOY_X 200
#define LEFT_JOY_Y 300
#define LEFT_JOY_RADIUS 150
#define LEFT_JOY_DEAD 25

// Right joystick  (Arrow keys)
#define RIGHT_JOY_X 600
#define RIGHT_JOY_Y 300
#define RIGHT_JOY_RADIUS 150
#define RIGHT_JOY_DEAD 25

// ================================================================
//  BUTTON POSITIONS  ← Edit these to move the buttons
//
//  Each button is a circle: centre (CX, CY) + RADIUS
// ================================================================

#define BTN_RADIUS 130  // shared radius for all buttons

// You can add / remove / reposition buttons freely here
#define BTN_A_X 700
#define BTN_A_Y 400
#define BTN_B_X 660
#define BTN_B_Y 50

// ================================================================
//  TOUCH PANEL INTERNALS  (no need to edit below this line)
// ================================================================

#define REPORT_ID 0x15
#define MAX_TOUCHES 5
#define EP_BUFSIZE 64
#define DEBUG_MS 150  // serial print throttle
#define VIBRATION_PIN 4

bool btnA = false;
bool btnB = false;
bool lastBtnA = false;
bool lastBtnB = false;
// ================================================================
//  HID KEYBOARD REPORT DESCRIPTOR
//
//  Sends standard USB keyboard reports over BLE so the OS sees
//  a normal keyboard — no driver needed, works in any game.
//
//  Report layout (8 bytes):
//    [0] Modifier keys  (Ctrl, Shift, Alt … all 0 here)
//    [1] Reserved       (always 0)
//    [2..7] Keycodes    (up to 6 simultaneous keys)
// ================================================================

static const uint8_t HID_REPORT_DESC[] = {
  0x05, 0x01,  // Usage Page (Generic Desktop)
  0x09, 0x06,  // Usage (Keyboard)
  0xA1, 0x01,  // Collection (Application)

  // Modifier byte
  0x05, 0x07,  //   Usage Page (Key Codes)
  0x19, 0xE0,  //   Usage Min (Left Ctrl)
  0x29, 0xE7,  //   Usage Max (Right GUI)
  0x15, 0x00,  //   Logical Min (0)
  0x25, 0x01,  //   Logical Max (1)
  0x75, 0x01,  //   Report Size (1)
  0x95, 0x08,  //   Report Count (8)
  0x81, 0x02,  //   Input (Data, Variable, Absolute)

  // Reserved byte
  0x75, 0x08,  //   Report Size (8)
  0x95, 0x01,  //   Report Count (1)
  0x81, 0x03,  //   Input (Constant)

  // 6 key slots
  0x05, 0x07,  //   Usage Page (Key Codes)
  0x19, 0x00,  //   Usage Min (0)
  0x29, 0x73,  //   Usage Max (115)
  0x15, 0x00,  //   Logical Min (0)
  0x25, 0x73,  //   Logical Max (115)
  0x75, 0x08,  //   Report Size (8)
  0x95, 0x06,  //   Report Count (6)
  0x81, 0x00,  //   Input (Data, Array)

  0xC0  // End Collection
};

// HID keycodes
#define KEY_W 0x1A
#define KEY_A 0x04
#define KEY_S 0x16
#define KEY_D 0x07
#define KEY_UP 0x52
#define KEY_DOWN 0x51
#define KEY_LEFT 0x50
#define KEY_RIGHT 0x4F
#define KEY_SPACE 0x2C
#define KEY_E 0x08

// ================================================================
//  TOUCH SLOT
// ================================================================

typedef struct {
  bool down;
  uint8_t id;
  int x, y;
  uint32_t down_ms;
} touch_t;

static touch_t slots[MAX_TOUCHES];

// ================================================================
//  BLE KEYBOARD STATE
//
//  key_slots[0..5] holds the 6 currently-pressed keycodes.
//  We rebuild this list every frame from joystick + button state.
// ================================================================

static uint8_t key_slots[6] = { 0 };

static void keys_clear() {
  memset(key_slots, 0, sizeof(key_slots));
}

static void keys_add(uint8_t kc) {
  for (int i = 0; i < 6; i++) {
    if (key_slots[i] == kc) return;  // already in
    if (key_slots[i] == 0) {
      key_slots[i] = kc;
      return;
    }
  }
}

// ================================================================
//  USB HOST
// ================================================================

static usb_host_client_handle_t client_hdl;
static usb_device_handle_t dev_hdl;
static bool dev_open = false;
static usb_transfer_t *xfer = NULL;
static uint8_t ep_addr = 0;

// ================================================================
//  BLE HID
// ================================================================

static NimBLEHIDDevice *ble_hid = nullptr;
static NimBLECharacteristic *ble_input = nullptr;
static NimBLEServer *ble_server = nullptr;
static bool ble_connected = false;

NimBLEStreamServer bleStream;

static void send_ble_report() {
  if (!ble_connected || !ble_input) return;
  uint8_t report[8] = { 0, 0,
                        key_slots[0], key_slots[1], key_slots[2],
                        key_slots[3], key_slots[4], key_slots[5] };
  ble_input->setValue(report, sizeof(report));
  ble_input->notify();
}

class BleServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *s, NimBLEConnInfo &i) override {
    ble_connected = true;
    Serial.println("[BLE] Connected");
  }
  void onDisconnect(NimBLEServer *s, NimBLEConnInfo &i, int r) override {
    ble_connected = false;
    Serial.println("[BLE] Disconnected — re-advertising");
    NimBLEDevice::startAdvertising();
  }
};

static void init_ble() {
  NimBLEDevice::init("Star 6 controller");
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);

  ble_server = NimBLEDevice::createServer();
  ble_server->setCallbacks(new BleServerCallbacks());

  ble_hid = new NimBLEHIDDevice(ble_server);
  ble_hid->setManufacturer("DIY");
  ble_hid->setPnp(0x02, 0x045E, 0x02FD, 0x0110);
  ble_hid->setHidInfo(0x00, 0x01);
  ble_hid->setReportMap((uint8_t *)HID_REPORT_DESC, sizeof(HID_REPORT_DESC));
  ble_input = ble_hid->getInputReport(0);
  ble_hid->startServices();
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->setAppearance(0x03C1);  // keyboard appearance
  adv->addServiceUUID(ble_hid->getHidService()->getUUID());
  adv->start();

  Serial.println("[BLE] Advertising as 'NES Touch Pad'");
}

// ================================================================
//  COORDINATE SCALING
// ================================================================

static inline int scale_x(int raw) {
  return (int)((long)raw * SCREEN_W / TOUCH_RAW_W);
}
static inline int scale_y(int raw) {
  return (int)((long)raw * SCREEN_H / TOUCH_RAW_H);
}

// ================================================================
//  JOYSTICK HELPER
//
//  Reads one touch point relative to a fixed anchor position
//  (the joystick centre defined in the config above).
//  Returns true if there is any directional input.
//
//  out_keys[] receives up to 2 keycodes (diagonal = 2 keys).
// ================================================================

static bool read_joystick(
  int touch_x, int touch_y,
  int anchor_x, int anchor_y,
  int radius, int deadzone,
  uint8_t k_up, uint8_t k_down, uint8_t k_left, uint8_t k_right,
  const char *label) {
  int dx = touch_x - anchor_x;
  int dy = touch_y - anchor_y;

  // Clamp to radius
  float mag = sqrtf((float)(dx * dx + dy * dy));
  if (mag > radius) {
    dx = (int)(dx * radius / mag);
    dy = (int)(dy * radius / mag);
    mag = radius;
  }

  // Deadzone
  bool active = false;
  if (abs(dx) > deadzone) {
    keys_add(dx < 0 ? k_left : k_right);
    active = true;
  }
  if (abs(dy) > deadzone) {
    keys_add(dy < 0 ? k_up : k_down);
    active = true;
  }
  return active;
}

// ================================================================
//  BUTTON HELPER
// ================================================================

static inline bool in_circle(int px, int py, int cx, int cy, int r) {
  int dx = px - cx, dy = py - cy;
  return (dx * dx + dy * dy) <= (r * r);
}

// ================================================================
//  MAIN CONTROLLER UPDATE — called every touch frame
// ================================================================

static uint32_t last_debug = 0;
void vibrate(uint16_t ms = 50) {
  analogWrite(VIBRATION_PIN, HIGH);
  delay(ms);
  analogWrite(VIBRATION_PIN, LOW);
}

static void update_controller() {

  keys_clear();

  for (int i = 0; i < MAX_TOUCHES; i++) {
    if (!slots[i].down) continue;

    int tx = slots[i].x;
    int ty = slots[i].y;

    if (in_circle(tx, ty, LEFT_JOY_X, LEFT_JOY_Y, LEFT_JOY_RADIUS)) {
      read_joystick(
        tx, ty,
        LEFT_JOY_X, LEFT_JOY_Y,
        LEFT_JOY_RADIUS, LEFT_JOY_DEAD,
        KEY_W, KEY_S, KEY_A, KEY_D,
        "LEFT");
    }

    if (in_circle(tx, ty, RIGHT_JOY_X, RIGHT_JOY_Y, RIGHT_JOY_RADIUS)) {
      read_joystick(
        tx, ty,
        RIGHT_JOY_X, RIGHT_JOY_Y,
        RIGHT_JOY_RADIUS, RIGHT_JOY_DEAD,
        KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT,
        "RIGHT");
    }

    if (in_circle(tx, ty, BTN_A_X, BTN_A_Y, BTN_RADIUS))
      keys_add(KEY_E);

    
  }

  // Send currently active keys over BLE
  if (ble_connected) {
    for (int i = 0; i < 6; i++) {
      if (key_slots[i] != 0) {
        bleStream.write(key_slots[i]);
      }
    }

    bleStream.write('\n');
  }
  lastBtnA = btnA;
  lastBtnB = btnB;
  
  


  send_ble_report();
}

// ================================================================
//  TOUCH REPORT PARSER  (unchanged USB HID touch parsing)
// ================================================================

static void decode_touch_report(const uint8_t *data, int len) {
  if (len < 6 || data[0] != REPORT_ID) return;

  bool touching = (data[1] & 0x40) != 0;  // 0x40 = finger down
  int raw_x = data[2] | (data[3] << 8);
  int raw_y = data[4] | (data[5] << 8);

  int x = scale_x(raw_x);
  int y = scale_y(raw_y);
  touch_t *s = &slots[0];  // single touch, always slot 0

  if (touching) {
    if (!s->down) {
      s->down_ms = millis();
      s->down = true;
      s->id = 0;
      Serial.printf("[DN] id=0  px(%d,%d)\n", x, y);
    }
    s->x = x;
    s->y = y;
  } else {
    if (s->down) {
      Serial.printf("[UP] id=0  held=%lums\n",
                    (unsigned long)(millis() - s->down_ms));
      s->down = false;
    }
  }

  update_controller();
}

// ================================================================
//  USB PLUMBING  (unchanged)
// ================================================================

static void transfer_cb(usb_transfer_t *t) {
  if (t->status == USB_TRANSFER_STATUS_COMPLETED && t->actual_num_bytes > 0)
    decode_touch_report(t->data_buffer, t->actual_num_bytes);
  usb_host_transfer_submit(t);
}

static void start_polling() {
  const usb_config_desc_t *cfg;
  usb_host_get_active_config_descriptor(dev_hdl, &cfg);

  int offset = 0, total = cfg->wTotalLength;
  const usb_intf_desc_t *intf = NULL;

  while (offset < total) {
    usb_standard_desc_t *d = (usb_standard_desc_t *)((uint8_t *)cfg + offset);
    if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE)
      intf = (usb_intf_desc_t *)d;
    if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_ENDPOINT && intf) {
      usb_ep_desc_t *ep = (usb_ep_desc_t *)d;
      if ((ep->bEndpointAddress & 0x80) && ((ep->bmAttributes & 0x03) == 0x03)) {
        ep_addr = ep->bEndpointAddress;
        break;
      }
    }
    offset += d->bLength;
  }

  if (!ep_addr) {
    Serial.println("[ERR] No interrupt IN endpoint");
    return;
  }

  usb_host_transfer_alloc(EP_BUFSIZE, 0, &xfer);
  xfer->device_handle = dev_hdl;
  xfer->bEndpointAddress = ep_addr;
  xfer->num_bytes = EP_BUFSIZE;
  xfer->callback = transfer_cb;
  xfer->context = NULL;
  usb_host_transfer_submit(xfer);

  Serial.println("\n[USB] Touch panel polling started");
  Serial.printf("[JOY] Left  centre (%d,%d) r=%d  →  W A S D\n",
                LEFT_JOY_X, LEFT_JOY_Y, LEFT_JOY_RADIUS);
  Serial.printf("[JOY] Right centre (%d,%d) r=%d  →  Arrows\n",
                RIGHT_JOY_X, RIGHT_JOY_Y, RIGHT_JOY_RADIUS);
}

static void client_event_cb(const usb_host_client_event_msg_t *msg, void *) {
  if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
    usb_host_device_open(client_hdl, msg->new_dev.address, &dev_hdl);
    dev_open = true;
    const usb_device_desc_t *desc;
    usb_host_get_device_descriptor(dev_hdl, &desc);
    Serial.printf("[USB] Connected  VID:%04X  PID:%04X\n",
                  desc->idVendor, desc->idProduct);
    usb_host_interface_claim(client_hdl, dev_hdl, 0, 0);
  } else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
    Serial.println("[USB] Disconnected");
    if (xfer) {
      usb_host_transfer_free(xfer);
      xfer = NULL;
    }
    if (dev_open) {
      usb_host_interface_release(client_hdl, dev_hdl, 0);
      usb_host_device_close(client_hdl, dev_hdl);
    }
    dev_open = false;
    ep_addr = 0;
    memset(slots, 0, sizeof(slots));
    keys_clear();
    send_ble_report();  // release all keys
  }
}

static void usb_host_task(void *) {
  usb_host_config_t host_cfg = {
    .skip_phy_setup = false,
    .intr_flags = ESP_INTR_FLAG_LEVEL1
  };
  usb_host_install(&host_cfg);

  usb_host_client_config_t client_cfg = {
    .is_synchronous = false,
    .max_num_event_msg = 5,
    .async = { .client_event_callback = client_event_cb, .callback_arg = NULL }
  };
  usb_host_client_register(&client_cfg, &client_hdl);

  bool polling_started = false;
  while (true) {
    usb_host_lib_handle_events(pdMS_TO_TICKS(10), NULL);
    usb_host_client_handle_events(client_hdl, pdMS_TO_TICKS(10));
    if (dev_open && !polling_started) {
      polling_started = true;
      start_polling();
    }
    if (!dev_open && polling_started) { polling_started = false; }
  }
}
char mappings[10];
char buffer[64];
int buf_index = 0;  // renamed from 'index' to avoid conflict with strings.h

void set_mappings(int key, char value) {
  if (key >= 1 && key <= 9) {
    mappings[key] = value;
  }
}

void process_message(char *msg) {
  if (strncmp(msg, "MAP:", 4) != 0)
    return;
  char *ptr = msg + 4;

  while (*ptr) {
    int key = 0;
    char value = 0;

    if (sscanf(ptr, "%d=%c", &key, &value) == 2) {
      set_mappings(key, value);
    }

    while (*ptr && *ptr != ';')
      ptr++;

    if (*ptr == ';')
      ptr++;
  }
}

void getMappings() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n') {
      buffer[buf_index] = '\0';
      process_message(buffer);
      buf_index = 0;
    } else {
      if (buf_index < (int)sizeof(buffer) - 1)
        buffer[buf_index++] = c;
    }
  }
}
// ================================================================
//  SETUP / LOOP
// ================================================================
void setColor(uint8_t r, uint8_t g, uint8_t b) {
  neopixelWrite(LED_PIN, g, r, b);  // NeoPixel order is G, R, B
}

// Then call it like:





void setup() {
  Serial.begin(115200);
  delay(1500);
  memset(slots, 0, sizeof(slots));
  keys_clear();
  init_ble();
  xTaskCreatePinnedToCore(usb_host_task, "usb_host", 8192, NULL, 2, NULL, 0);
  pinMode(VIBRATION_PIN, OUTPUT);
  digitalWrite(VIBRATION_PIN, LOW);
  vibrate(40);
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(10));



  if (!ble_connected) {
    // Alternate blue and green every 500 ms
    setColor(0, 255, 0);  // green
  } 
  if (ble_connected) {
    // Alternate blue and green every 500 ms
    setColor(0,0 ,255);  // green
  } 
}