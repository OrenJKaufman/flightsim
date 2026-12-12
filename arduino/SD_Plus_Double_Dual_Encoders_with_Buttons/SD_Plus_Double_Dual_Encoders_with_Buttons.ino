// Uncomment the line below to print to Serial Monitor instead of using CmdMessenger
// #define DEBUG

#define ENCODER_OPTIMIZE_INTERRUPTS
#include <Encoder.h>

#define DEBOUNCER_TIMEOUT 2
#include "./lib/debouncer/debouncer.h"

#define AUTHOR_KEY     "AUTH KEY"
#define DEVICE_NAME    "Double Dual Encoders with Buttons"
#define DEVICE_VERSION "1.0.0"
// Unique GUID for SPAD.neXt (generate a new one if building multiple distinct devices)
#define DEVICE_GUID    "{E4B8A2F1-6C3D-491E-9A7B-2F5D8C1E04A9}"

#ifndef DEBUG
#include <CmdMessenger.h>
CmdMessenger messenger(Serial);

// SPAD.neXt Serial V2 Channels
enum {
  kGeneral   = 0, // General commands (INIT, CONFIG, STATESCAN)
  kCommand   = 1, // Data commands to SPAD.neXt
  kEvent     = 2, // Events from SPAD.neXt (START, STOP)
  kDebug     = 3, // Debug messages to SPAD.neXt log
  kSimEvent  = 4, // Simulation events
  kData      = 5, // Data updates
  kLed       = 6, // LED updates
  kDisplay   = 7, // Display updates
  kInput     = 8  // Input updates to SPAD.neXt
};

bool spadReady = false;

// Extract just the sketch filename from the __FILE__ path
const char* getSketchName() {
  const char* slash = strrchr(__FILE__, '/');
  const char* backslash = strrchr(__FILE__, '\\');
  const char* name = __FILE__;

  if (slash && slash + 1 > name) name = slash + 1;
  if (backslash && backslash + 1 > name) name = backslash + 1;
  return name;
}
#endif

// Group everything needed for one rotary encoder axis
struct KnobControl {
  const char* label;
  const char* spadTag;
  int id;
  int step;
  bool registerInConfig;
  Encoder encoder;
  Debouncer<long> debouncer;
  long lastPosition;

  KnobControl(const char* lbl, const char* tag, int ctrlId, int stepVal, bool regConfig, uint8_t pinA, uint8_t pinB)
    : label(lbl), spadTag(tag), id(ctrlId), step(stepVal), registerInConfig(regConfig),
      encoder(pinA, pinB), debouncer(DEBOUNCER_TIMEOUT), lastPosition(0) {}
};

// Group everything needed for one button
struct ButtonControl {
  const char* label;
  const char* spadTag;
  const char* routeToTag; // nullptr if standalone button; target encoder tag if routed
  int id;
  uint8_t pin;
  DebouncedSwitch sw;
  bool wasClosed;

  ButtonControl(const char* lbl, const char* tag, const char* routeTag, int ctrlId, uint8_t p)
    : label(lbl), spadTag(tag), routeToTag(routeTag), id(ctrlId), pin(p),
      sw(p, DEBOUNCER_TIMEOUT), wasClosed(false) {}
};

// Define all 4 encoder axes:
// Only the first axis of each double encoder sets registerInConfig = true so SPAD registers ID 1000 and 2000 once
KnobControl knobs[] = {
  {"Left Inner",  "E_LEFT_KNOB",  1000,   1, true,  0, 18},
  {"Left Outer",  "E_LEFT_KNOB",  1000, 100, false, 1, 15},
  {"Right Inner", "E_RIGHT_KNOB", 2000,   1, true,  3, 8},
  {"Right Outer", "E_RIGHT_KNOB", 2000, 100, false, 2, 9}
};

// Define all 6 buttons: {Label, SPAD Tag, Route Target Tag, ID, Pin}
ButtonControl buttons[] = {
  {"Left Knob Button",  "B_LEFT_KNOB",  "E_LEFT_KNOB",  3000, 21},
  {"Left Button A",     "B_LEFT_A",     nullptr,        4000, 19},
  {"Left Button B",     "B_LEFT_B",     nullptr,        5000, 20},
  {"Right Knob Button", "B_RIGHT_KNOB", "E_RIGHT_KNOB", 6000, 4},
  {"Right Button A",    "B_RIGHT_A",    nullptr,        7000, 6},
  {"Right Button B",    "B_RIGHT_B",    nullptr,        8000, 5}
};

#ifndef DEBUG
// Handle SPAD.neXt Channel 0 requests (INIT, CONFIG, STATESCAN)
void onGeneralCommand() {
  char* cmd = messenger.readStringArg();

  if (strcmp(cmd, "INIT") == 0) {
    messenger.sendCmdStart(kGeneral);
    messenger.sendCmdArg("SPAD");
    messenger.sendCmdArg(DEVICE_GUID);
    messenger.sendCmdArg(DEVICE_NAME);
    messenger.sendCmdArg(2); // Serial Protocol Version 2
    messenger.sendCmdArg(DEVICE_VERSION);
    messenger.sendCmdArg("AUTHOR=" AUTHOR_KEY);
    messenger.sendCmdEnd();
  } 
  else if (strcmp(cmd, "CONFIG") == 0) {
    messenger.sendCmdStart(kGeneral);
    messenger.sendCmdArg("OPTION");
    messenger.sendCmdArg("ISGENERIC=1");
    messenger.sendCmdArg("PAGESUPPORT=1");
    messenger.sendCmdArg("NO_DISPLAY_CLEAR=1");
    messenger.sendCmdEnd();

    // Register the 2 double encoders (ID 1000 and ID 2000) with SPAD.neXt
    for (const auto& knob : knobs) {
      if (!knob.registerInConfig) continue;

      messenger.sendCmdStart(kGeneral);
      messenger.sendCmdArg("INPUT");
      messenger.sendCmdArg(knob.id);
      messenger.sendCmdArg(knob.spadTag);
      messenger.sendCmdArg("ENCODER");
      messenger.sendCmdArg("SPAD_DOUBLE_ENCODER");
      messenger.sendCmdEnd();
    }

    // Register all 6 pushbuttons with SPAD.neXt
    for (const auto& btn : buttons) {
      messenger.sendCmdStart(kGeneral);
      messenger.sendCmdArg("INPUT");
      messenger.sendCmdArg(btn.id);
      messenger.sendCmdArg(btn.spadTag);
      messenger.sendCmdArg("PUSHBUTTON");
      messenger.sendCmdArg("SPAD_PUSHBUTTON");

      // Hide routed buttons and forward their events to their parent double encoder
      if (btn.routeToTag != nullptr) {
        char routeOpt[32];
        snprintf(routeOpt, sizeof(routeOpt), "ROUTETO=%s", btn.routeToTag);
        messenger.sendCmdArg("HIDDEN=1");
        messenger.sendCmdArg(routeOpt);
      }

      messenger.sendCmdEnd();
    }

    // Signal end of configuration phase
    messenger.sendCmd(kGeneral, "CONFIG");
  } 
  else if (strcmp(cmd, "SCANSTATE") == 0) {
    messenger.sendCmdStart(kGeneral);
    messenger.sendCmdArg("STATESCAN");
    messenger.sendCmdArg(1);
    messenger.sendCmdEnd();

    // Report initial state of all buttons
    for (const auto& btn : buttons) {
      messenger.sendCmdStart(kInput);
      messenger.sendCmdArg(btn.id);
      messenger.sendCmdArg(btn.sw.isClosed() ? 1 : 0);
      messenger.sendCmdEnd();
    }

    messenger.sendCmdStart(kGeneral);
    messenger.sendCmdArg("STATESCAN");
    messenger.sendCmdArg(2);
    messenger.sendCmdEnd();
  }
}

// Handle SPAD.neXt Channel 2 events (START, STOP)
void onEventCommand() {
  char* evt = messenger.readStringArg();

  if (strcmp(evt, "START") == 0) {
    char debugMsg[96];
    snprintf(debugMsg, sizeof(debugMsg), "Sketch: %s | %s v%s started", getSketchName(), DEVICE_NAME, DEVICE_VERSION);
    messenger.sendCmd(kDebug, debugMsg);

    spadReady = true;
  } else if (strcmp(evt, "STOP") == 0) {
    spadReady = false;
  }
}
#endif

// Send input events to either Serial Monitor (DEBUG) or SPAD.neXt (CmdMessenger)
void sendInputEvent(const char* label, int id, int value) {
#ifdef DEBUG
  Serial.print(label);
  Serial.print(" | ID: ");
  Serial.print(id);
  Serial.print(" | Value: ");
  Serial.println(value);
#else
  if (!spadReady) return; // Wait until SPAD.neXt completes handshake and sends START

  messenger.sendCmdStart(kInput); // Channel 8: send input state to SPAD.neXt
  messenger.sendCmdArg(id);       // Input ID
  messenger.sendCmdArg(value);    // Step value (+1/-1, +100/-100) or button state (1/0)
  messenger.sendCmdEnd();
#endif
}

void setup() {
  for (auto& btn : buttons) {
    pinMode(btn.pin, INPUT_PULLUP);
  }

  Serial.begin(115200);

#ifdef DEBUG
  while (!Serial); // Wait for Serial Monitor to open (specific to Pro Micro)
  Serial.println(DEVICE_NAME " v" DEVICE_VERSION " (DEBUG MODE):");
#else
  messenger.printLfCr();
  messenger.attach(kGeneral, onGeneralCommand);
  messenger.attach(kEvent, onEventCommand);
#endif
}

void loop() {
#ifndef DEBUG
  messenger.feedinSerialData(); // Process incoming serial data from SPAD.neXt
#endif

  // 1. Process all knobs
  for (auto& knob : knobs) {
    knob.debouncer.debounce(knob.encoder.read() / 2);

    if (knob.debouncer.hasChanged()) {
      long debouncedValue = knob.debouncer.getDebounced();
      int stepValue = (debouncedValue < knob.lastPosition) ? -knob.step : knob.step;
      knob.lastPosition = debouncedValue;
      sendInputEvent(knob.label, knob.id, stepValue);
    }
  }

  // 2. Process all buttons
  for (auto& btn : buttons) {
    btn.sw.debounce();
    bool isClosed = btn.sw.isClosed();

    if (isClosed && !btn.wasClosed) {
      sendInputEvent(btn.label, btn.id, 1);
    } else if (btn.sw.isOpen() && btn.wasClosed) {
      sendInputEvent(btn.label, btn.id, 0);
    }

    btn.wasClosed = isClosed;
  }

#ifdef DEBUG
  // 3. Reset all knobs if a character is sent from Serial Monitor
  if (Serial.available()) {
    Serial.read();
    Serial.println("Reset all knobs to zero");
    for (auto& knob : knobs) {
      knob.encoder.write(0);
      knob.lastPosition = 0;
      knob.debouncer.debounce(0);
    }
  }
#endif
}
