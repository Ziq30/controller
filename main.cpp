/*
 * ESP32-S3 TOUCHSCREEN XBOX GAMEPAD
 * -------------------------------------------------------------------
 * Library required:  h2zero/NimBLE-Arduino 2.x  (Library Manager)
 */

#include "usb/usb_host.h"
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>
#include <NimBLECharacteristic.h>
#include <math.h>

// ═══════════════════════════════════════════════════════════════
// ① PANEL RAW RANGE
// ═══════════════════════════════════════════════════════════════

#define TOUCH_RAW_W   65535
#define TOUCH_RAW_H   65535

// ═══════════════════════════════════════════════════════════════
// ② LOGICAL RESOLUTION
// ═══════════════════════════════════════════════════════════════

#define SCREEN_W   800
#define SCREEN_H   495

// ═══════════════════════════════════════════════════════════════
// ③ ZONE SPLITS
//
//  |<── LEFT STICK ──>|<── RIGHT STICK ──>|<── FACE BUTTONS ──>|
//  0              SPLIT_X          BUTTON_SPLIT_X           SCREEN_W
// ═══════════════════════════════════════════════════════════════

#define SPLIT_X         390   // divides left stick / right side
#define BUTTON_SPLIT_X  590   // within right side: stick zone / button zone

// ═══════════════════════════════════════════════════════════════
// ④ JOYSTICK CONFIG  (shared by both sticks)
// ═══════════════════════════════════════════════════════════════

#define JOY_RADIUS    168
#define JOY_DEADZONE   30

#define BTN_CX        700    // centre X of the face-button diamond
#define BTN_CY        248    // centre Y of the face-button diamond
#define BTN_OFFSET     75    // pixels from centre to each button centre
#define BTN_RADIUS     55    // hit-circle radius for each button

// Derived button centres — Xbox diamond:  Y=top  B=bottom  X=left  A=right
#define BTN_Y_CX   BTN_CX
#define BTN_Y_CY  (BTN_CY - BTN_OFFSET)

#define BTN_B_CX   BTN_CX
#define BTN_B_CY  (BTN_CY + BTN_OFFSET)

#define BTN_X_CX  (BTN_CX - BTN_OFFSET)
#define BTN_X_CY   BTN_CY

#define BTN_A_CX  (BTN_CX + BTN_OFFSET)
#define BTN_A_CY   BTN_CY

// ═══════════════════════════════════════════════════════════════
// ⑥ DEBUG THROTTLE
// ═══════════════════════════════════════════════════════════════

#define DEBUG_INTERVAL_MS   150

// ═══════════════════════════════════════════════════════════════
// ⑦ TOUCH REPORT CONFIG
// ═══════════════════════════════════════════════════════════════

#define REPORT_ID    0x15
#define MAX_TOUCHES  5

static const uint8_t HID_REPORT_DESC[] = {
  0x05, 0x01,        // Usage Page (Generic Desktop)
  0x09, 0x05,        // Usage (Gamepad)
  0xA1, 0x01,        // Collection (Application)
  0x85, 0x01,        //   Report ID (1)

  // ── Left stick X / Y ───────────────────────────────────────
  0x09, 0x30,        //   Usage (X)
  0x09, 0x31,        //   Usage (Y)
  // ── Right stick Rx / Ry ────────────────────────────────────
  0x09, 0x33,        //   Usage (Rx)
  0x09, 0x34,        //   Usage (Ry)
  0x15, 0x81,        //   Logical Minimum (–127)
  0x25, 0x7F,        //   Logical Maximum (+127)
  0x75, 0x08,        //   Report Size (8 bits)
  0x95, 0x04,        //   Report Count (4)  → 4 bytes
  0x81, 0x02,        //   Input (Data, Variable, Absolute)

  // ── Face buttons  A B X Y ──────────────────────────────────
  0x05, 0x09,        //   Usage Page (Button)
  0x19, 0x01,        //   Usage Minimum (Button 1 = A)
  0x29, 0x04,        //   Usage Maximum (Button 4 = Y)
  0x15, 0x00,        //   Logical Minimum (0)
  0x25, 0x01,        //   Logical Maximum (1)
  0x75, 0x01,        //   Report Size (1 bit)
  0x95, 0x04,        //   Report Count (4)
  0x81, 0x02,        //   Input (Data, Variable, Absolute)

  // ── Padding to complete the byte ───────────────────────────
  0x75, 0x04,        //   Report Size (4 bits)
  0x95, 0x01,        //   Report Count (1)
  0x81, 0x03,        //   Input (Constant)

  0xC0               // End Collection
};

// ═══════════════════════════════════════════════════════════════
// TOUCH SLOT
// ═══════════════════════════════════════════════════════════════

typedef struct {
  bool     down;
  uint8_t  id;
  int      x, y;
  int      anchor_x, anchor_y;
  uint32_t down_ms;
} touch_t;

static touch_t slots[MAX_TOUCHES];

// ═══════════════════════════════════════════════════════════════
// BUTTON / AXIS STATES
// ═══════════════════════════════════════════════════════════════

static bool  btn_a, btn_b, btn_x, btn_y;
static int8_t axis_lx = 0, axis_ly = 0;   // left  stick –127…+127
static int8_t axis_rx = 0, axis_ry = 0;   // right stick –127…+127

// ═══════════════════════════════════════════════════════════════
// USB HOST
// ═══════════════════════════════════════════════════════════════

static usb_host_client_handle_t client_hdl;
static usb_device_handle_t      dev_hdl;
static bool                     dev_open = false;
static usb_transfer_t          *xfer     = NULL;
static uint8_t                  ep_addr  = 0;

#define EP_BUFSIZE 64

// ═══════════════════════════════════════════════════════════════
// BLUETOOTH HID
// ═══════════════════════════════════════════════════════════════

static NimBLEHIDDevice      *ble_hid     = nullptr;
static NimBLECharacteristic *ble_input   = nullptr;
static NimBLEServer         *ble_server  = nullptr;
static bool                  ble_connected = false;

static void send_ble_report() {

  if (!ble_connected || ble_input == nullptr)
    return;

  uint8_t buttons =
    (btn_a ? 0x01 : 0x00) |
    (btn_b ? 0x02 : 0x00) |
    (btn_x ? 0x04 : 0x00) |
    (btn_y ? 0x08 : 0x00);

  uint8_t report[5] = {
    (uint8_t)axis_lx,
    (uint8_t)axis_ly,
    (uint8_t)axis_rx,
    (uint8_t)axis_ry,
    buttons
  };

  ble_input->setValue(report, sizeof(report));
  ble_input->notify();
}

// ─── BLE server callbacks ────────────────────────────────────

class BleServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *srv, NimBLEConnInfo &info) override {
    ble_connected = true;
    Serial.println("[BLE] Host connected");
  }
  void onDisconnect(NimBLEServer *srv, NimBLEConnInfo &info, int reason) override {
    ble_connected = false;
    Serial.println("[BLE] Host disconnected — advertising again");
    NimBLEDevice::startAdvertising();
  }
};

static void init_ble() {

  NimBLEDevice::init("Xbox Touch Pad");
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);

  ble_server = NimBLEDevice::createServer();
  ble_server->setCallbacks(new BleServerCallbacks());

  ble_hid = new NimBLEHIDDevice(ble_server);
  ble_hid->setManufacturer("DIY");
  ble_hid->setPnp(0x02, 0x045E, 0x02FD, 0x0110);  // Microsoft PnP IDs
  ble_hid->setHidInfo(0x00, 0x01);

  ble_hid->setReportMap(
    (uint8_t *)HID_REPORT_DESC,
    sizeof(HID_REPORT_DESC)
  );

  ble_input = ble_hid->getInputReport(1);

  ble_hid->startServices();

  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->setAppearance(0x03C4);   // gamepad appearance code
  adv->addServiceUUID(ble_hid->getHidService()->getUUID());
  adv->start();

  Serial.println("[BLE] Advertising as 'Xbox Touch Pad'");
}

// ═══════════════════════════════════════════════════════════════
// COORDINATE SCALING
// ═══════════════════════════════════════════════════════════════

static inline int scale_x(int raw) {
  return (int)((long)raw * SCREEN_W / TOUCH_RAW_W);
}

static inline int scale_y(int raw) {
  return (int)((long)raw * SCREEN_H / TOUCH_RAW_H);
}

// ═══════════════════════════════════════════════════════════════
// HELPERS
// ═══════════════════════════════════════════════════════════════

static inline bool in_circle(int px, int py, int cx, int cy, int r) {
  int dx = px - cx;
  int dy = py - cy;
  return (dx * dx + dy * dy) <= (r * r);
}

static void print_compass(const char *dir) {
  Serial.printf("  %s %s %s\n",
    strcmp(dir,"UL")==0?"▖":"·",
    strcmp(dir,"U")==0 ?"▲":"·",
    strcmp(dir,"UR")==0?"▗":"·");
  Serial.printf("  %s %s %s\n",
    strcmp(dir,"L")==0 ?"◄":"·",
    strcmp(dir,"C")==0 ?"○":"·",
    strcmp(dir,"R")==0 ?"►":"·");
  Serial.printf("  %s %s %s\n",
    strcmp(dir,"DL")==0?"▘":"·",
    strcmp(dir,"D")==0 ?"▼":"·",
    strcmp(dir,"DR")==0?"▝":"·");
}

static void print_button_banner() {
  Serial.printf(
    "  A:%s  B:%s  X:%s  Y:%s\n",
    btn_a ? "[A]" : " · ",
    btn_b ? "[B]" : " · ",
    btn_x ? "[X]" : " · ",
    btn_y ? "[Y]" : " · "
  );
}

static void set_button(const char *name, bool *state, bool pressed) {
  if (*state != pressed) {
    *state = pressed;
    Serial.printf("\n┌─ BUTTON ──────────────────────┐\n");
    Serial.printf("│  %-6s  %s\n",
      name,
      pressed ? "▼ PRESSED" : "▲ released");
    print_button_banner();
    Serial.printf("└───────────────────────────────┘\n");
  }
}

static bool     ljoy_was_active = false;
static bool     rjoy_was_active = false;
static char     l_last_dir[4]   = "C";
static char     r_last_dir[4]   = "C";
static uint32_t l_last_print    = 0;
static uint32_t r_last_print    = 0;

static void process_joystick(touch_t *t,
                              int8_t  *ax,
                              int8_t  *ay,
                              const char *label,
                              char    *last_dir,
                              uint32_t *last_print) {

  int dx = t->x - t->anchor_x;
  int dy = t->y - t->anchor_y;

  float mag = sqrtf((float)(dx * dx + dy * dy));

  // Clamp to radius
  if (mag > JOY_RADIUS) {
    dx  = (int)((float)dx * JOY_RADIUS / mag);
    dy  = (int)((float)dy * JOY_RADIUS / mag);
    mag = JOY_RADIUS;
  }

  // Apply deadzone
  if (abs(dx) < JOY_DEADZONE) dx = 0;
  if (abs(dy) < JOY_DEADZONE) dy = 0;

  // Scale to –127…+127
  *ax = (int8_t)((dx * 127) / JOY_RADIUS);
  *ay = (int8_t)((dy * 127) / JOY_RADIUS);

  // Debug compass
  int jx  = (dx * 100) / JOY_RADIUS;
  int jy  = (dy * 100) / JOY_RADIUS;
  int pct = (int)(mag * 100.0f / JOY_RADIUS);
  if (pct > 100) pct = 100;

  const char *dir = "C";
  if      (jx == 0 && jy == 0) dir = "C";
  else if (abs(jx) < 40)       dir = (jy < 0) ? "U"  : "D";
  else if (abs(jy) < 40)       dir = (jx < 0) ? "L"  : "R";
  else if (jx < 0 && jy < 0)   dir = "UL";
  else if (jx > 0 && jy < 0)   dir = "UR";
  else if (jx < 0 && jy > 0)   dir = "DL";
  else                          dir = "DR";

  bool dir_changed     = strcmp(dir, last_dir) != 0;
  bool interval_passed = (millis() - *last_print) >= DEBUG_INTERVAL_MS;

  if (dir_changed || interval_passed) {
    *last_print = millis();
    strncpy(last_dir, dir, 4);

    Serial.printf("\n┌─ %s STICK ─────────────────┐\n", label);
    Serial.printf("│  X:%+4d%%  Y:%+4d%%  str:%3d%%\n", jx, jy, pct);
    Serial.printf("│  HID  X:%+4d  Y:%+4d\n", *ax, *ay);
    Serial.printf("│  anchor(%4d,%4d) → now(%4d,%4d)\n",
      t->anchor_x, t->anchor_y, t->x, t->y);
    print_compass(dir);
    Serial.printf("└────────────────────────────────┘\n");
  }
}

// ═══════════════════════════════════════════════════════════════
// FACE BUTTON SCAN  (right-half outer zone only)
// ═══════════════════════════════════════════════════════════════

static void process_buttons() {

  bool a = false, b = false, x = false, y = false;

  for (int i = 0; i < MAX_TOUCHES; i++) {

    if (!slots[i].down) continue;

    int tx = slots[i].x;
    int ty = slots[i].y;

    // Only test touches that are in the button zone (right quarter)
    if (tx < BUTTON_SPLIT_X) continue;

    if (in_circle(tx, ty, BTN_A_CX, BTN_A_CY, BTN_RADIUS)) a = true;
    if (in_circle(tx, ty, BTN_B_CX, BTN_B_CY, BTN_RADIUS)) b = true;
    if (in_circle(tx, ty, BTN_X_CX, BTN_X_CY, BTN_RADIUS)) x = true;
    if (in_circle(tx, ty, BTN_Y_CX, BTN_Y_CY, BTN_RADIUS)) y = true;
  }

  set_button("A", &btn_a, a);
  set_button("B", &btn_b, b);
  set_button("X", &btn_x, x);
  set_button("Y", &btn_y, y);
}

// ═══════════════════════════════════════════════════════════════
// CONTROLLER UPDATE
// ═══════════════════════════════════════════════════════════════

static void update_controller() {

  bool l_active = false;
  bool r_active = false;

  for (int i = 0; i < MAX_TOUCHES; i++) {

    if (!slots[i].down) continue;

    int tx = slots[i].x;

    // Left stick: touch on left half
    if (!l_active && tx < SPLIT_X) {
      process_joystick(&slots[i], &axis_lx, &axis_ly,
                       "LEFT", l_last_dir, &l_last_print);
      l_active = true;
    }

    // Right stick: touch in right-half inner zone (between SPLIT_X and BUTTON_SPLIT_X)
    if (!r_active && tx >= SPLIT_X && tx < BUTTON_SPLIT_X) {
      process_joystick(&slots[i], &axis_rx, &axis_ry,
                       "RIGHT", r_last_dir, &r_last_print);
      r_active = true;
    }
  }

  // Left stick released — reset to centre
  if (!l_active && ljoy_was_active) {
    axis_lx = 0;
    axis_ly = 0;
    strncpy(l_last_dir, "C", sizeof(l_last_dir));
    l_last_print = 0;
    Serial.println("\n┌─ LEFT STICK ───────────────────┐");
    Serial.println("│  Released — back to centre");
    print_compass("C");
    Serial.println("└────────────────────────────────┘");
  }

  // Right stick released — reset to centre
  if (!r_active && rjoy_was_active) {
    axis_rx = 0;
    axis_ry = 0;
    strncpy(r_last_dir, "C", sizeof(r_last_dir));
    r_last_print = 0;
    Serial.println("\n┌─ RIGHT STICK ──────────────────┐");
    Serial.println("│  Released — back to centre");
    print_compass("C");
    Serial.println("└────────────────────────────────┘");
  }

  ljoy_was_active = l_active;
  rjoy_was_active = r_active;

  process_buttons();

  send_ble_report();
}

// ═══════════════════════════════════════════════════════════════
// TOUCH REPORT PARSER
// ═══════════════════════════════════════════════════════════════

static void decode_touch_report(const uint8_t *data, int len) {

  if (len < 2)               return;
  if (data[0] != REPORT_ID)  return;

  uint8_t count = data[1];
  bool seen[MAX_TOUCHES] = {0};
  int offset = 2;

  for (int i = 0; i < count; i++) {

    if ((offset + 5) > len) break;

    bool    touching = (data[offset] & 0x01) != 0;
    uint8_t id       = (data[offset] >> 1) & 0x0F;
    int     raw_x    = data[offset+1] | (data[offset+2] << 8);
    int     raw_y    = data[offset+3] | (data[offset+4] << 8);
    offset += 5;

    if (id >= MAX_TOUCHES) continue;

    seen[id] = true;

    int x = scale_x(raw_x);
    int y = scale_y(raw_y);

    touch_t *s = &slots[id];

    if (touching) {
      if (!s->down) {
        s->anchor_x = x;
        s->anchor_y = y;
        s->down_ms  = millis();
        s->down     = true;
        s->id       = id;

        const char *zone =
          (x < SPLIT_X)        ? "LEFT STICK" :
          (x < BUTTON_SPLIT_X) ? "RIGHT STICK" :
                                  "FACE BUTTONS";

        Serial.printf(
          "\n[DN] id=%d  raw(%5d,%5d) → px(%4d,%4d)  %s\n",
          id, raw_x, raw_y, x, y, zone
        );
      }
      s->x = x;
      s->y = y;
    }
  }

  // Infer releases
  for (int i = 0; i < MAX_TOUCHES; i++) {
    if (slots[i].down && !seen[i]) {
      Serial.printf("[UP] id=%d  held=%lums\n",
        i, (unsigned long)(millis() - slots[i].down_ms));
      slots[i].down = false;
    }
  }

  update_controller();
}

// ═══════════════════════════════════════════════════════════════
// USB PLUMBING
// ═══════════════════════════════════════════════════════════════

static void transfer_cb(usb_transfer_t *t) {
  if (t->status == USB_TRANSFER_STATUS_COMPLETED && t->actual_num_bytes > 0) {
    decode_touch_report(t->data_buffer, t->actual_num_bytes);
  }
  usb_host_transfer_submit(t);
}

static void start_polling() {

  const usb_config_desc_t *cfg;
  usb_host_get_active_config_descriptor(dev_hdl, &cfg);

  int offset = 0;
  int total  = cfg->wTotalLength;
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
  xfer->device_handle    = dev_hdl;
  xfer->bEndpointAddress = ep_addr;
  xfer->num_bytes        = EP_BUFSIZE;
  xfer->callback         = transfer_cb;
  xfer->context          = NULL;
  usb_host_transfer_submit(xfer);

  Serial.println("\n╔══════════════════════════════════════════════╗");
  Serial.println("║      ESP32-S3 XBOX TOUCH GAMEPAD             ║");
  Serial.println("╠══════════════════════════════════════════════╣");
  Serial.printf( "║  Panel    : 105 mm × 65 mm                   ║\n");
  Serial.printf( "║  Raw      : %5d × %-5d                   ║\n", TOUCH_RAW_W, TOUCH_RAW_H);
  Serial.printf( "║  Logical  : %5d × %-5d px                ║\n", SCREEN_W, SCREEN_H);
  Serial.printf( "║  Zones    : L-stick | R-stick | Buttons      ║\n");
  Serial.printf( "║             0-%3d   | %3d-%3d | %3d-%3d      ║\n",
    SPLIT_X-1, SPLIT_X, BUTTON_SPLIT_X-1, BUTTON_SPLIT_X, SCREEN_W);
  Serial.printf( "║  BLE axes : X/Y (left stick), Rx/Ry (right)  ║\n");
  Serial.printf( "║  Buttons  : A  B  X  Y (diamond layout)       ║\n");
  Serial.println("╚══════════════════════════════════════════════╝\n");
}

static void client_event_cb(const usb_host_client_event_msg_t *msg, void *arg) {

  if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {

    usb_host_device_open(client_hdl, msg->new_dev.address, &dev_hdl);
    dev_open = true;

    const usb_device_desc_t *desc;
    usb_host_get_device_descriptor(dev_hdl, &desc);
    Serial.printf("[USB] Connected  VID:%04X  PID:%04X\n",
      desc->idVendor, desc->idProduct);

    usb_host_interface_claim(client_hdl, dev_hdl, 0, 0);
  }

  else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {

    Serial.println("[USB] Disconnected");

    if (xfer) { usb_host_transfer_free(xfer); xfer = NULL; }

    if (dev_open) {
      usb_host_interface_release(client_hdl, dev_hdl, 0);
      usb_host_device_close(client_hdl, dev_hdl);
    }

    dev_open = false;
    ep_addr  = 0;

    memset(slots, 0, sizeof(slots));
    btn_a = btn_b = btn_x = btn_y = false;
    axis_lx = axis_ly = axis_rx = axis_ry = 0;
    ljoy_was_active = rjoy_was_active = false;
  }
}

static void usb_host_task(void *arg) {

  const usb_host_config_t hcfg = {
    .skip_phy_setup = false,
    .intr_flags     = ESP_INTR_FLAG_LEVEL1
  };
  usb_host_install(&hcfg);

  const usb_host_client_config_t ccfg = {
    .is_synchronous    = false,
    .max_num_event_msg = 5,
    .async = {
      .client_event_callback = client_event_cb,
      .callback_arg          = NULL
    }
  };
  usb_host_client_register(&ccfg, &client_hdl);

  bool polling_started = false;

  while (true) {
    usb_host_lib_handle_events(pdMS_TO_TICKS(10), NULL);
    usb_host_client_handle_events(client_hdl, pdMS_TO_TICKS(10));

    if (dev_open && !polling_started) { polling_started = true;  start_polling(); }
    if (!dev_open && polling_started) { polling_started = false; }
  }
}

// ═══════════════════════════════════════════════════════════════
// SETUP / LOOP
// ═══════════════════════════════════════════════════════════════

void setup() {

  Serial.begin(115200);
  delay(1500);

  memset(slots, 0, sizeof(slots));
  btn_a = btn_b = btn_x = btn_y = false;
  axis_lx = axis_ly = axis_rx = axis_ry = 0;
  ljoy_was_active = rjoy_was_active = false;

  init_ble();

  xTaskCreatePinnedToCore(
    usb_host_task, "usb_host",
    8192, NULL, 2, NULL, 0
  );
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(10));
}

/*
 * Next steps:
 * 1. Refine dead-zone / sensitivity per stick
 * 2. Add LB / RB bumpers (two more button zones top-edge of right half)
 * 3. Add LT / RT triggers (analog, map to Z / Rz axes)
 * 4. Add Menu / View buttons (small zones near centre split)
 * 5. Bluetooth ✓  done — BLE HID gamepad dual stick + A/B/X/Y
 */