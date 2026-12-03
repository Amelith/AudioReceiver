// put millis() into IRAM (used in ISR)
#define CONFIG_ARDUINO_ISR_IRAM 1

#include <AudioTools.h>
#include <BluetoothA2DPSink.h>
#include <BluetoothSerial.h>
#include <Stream.h>
#include <SPIFFS.h>

#include "config.h"

uint8_t highVolumePercent = DEFAULT_VOLUME_HIGH_PERCENT;
uint8_t lowVolumePercent = DEFAULT_VOLUME_LOW_PERCENT;
bool useHighVolume = true; // true = high volume, false = low volume
bool switchChanged = false;

bool buttonPressed = false;
bool enableButton = true;
bool isPlaying = false;

I2SStream out;
BluetoothA2DPSink a2dpSink(out);
BluetoothSerial btSerial;

void lt(void *pvParameters);

void IRAM_ATTR handleButtonPress();
void IRAM_ATTR handleSwitchToggle();

void setupA2DP();
void onAudioStateChanged(esp_a2d_audio_state_t state, void*);
void onConnectionChanged(esp_a2d_connection_state_t state, void*);
void onBluetoothSerialConnection(esp_spp_cb_event_t event, esp_spp_cb_param_t* param);

void loadConfig();
void setConfig(String key, String value);
void mute(bool setVol = true);
void unmute(bool setVol = true);
void setVolume();
uint8_t volumePercentToValue(uint8_t percent);
uint8_t volumeValueToPercent(uint8_t value);

String readSerialInput(Stream& serial);
void handleCommand(String cmd);
template <typename... Args>
void serialPrintf(const char* s, Args... args);

void setup() {
    Serial.begin(115200);
    if (MUTE >= 0) {
        pinMode(MUTE, OUTPUT);
        // mute until playback starts
        digitalWrite(MUTE, HIGH);
    }

    setupA2DP();
    a2dpSink.set_volume(0);

    if (!btSerial.begin(BT_NAME)) {
        Serial.println("Bluetooth Serial failed to start");
        while(true);
    }
    btSerial.register_callback(onBluetoothSerialConnection);

    if (VOLUME_SWITCH >= 0) {
        pinMode(VOLUME_SWITCH, INPUT_PULLUP);
        attachInterrupt(digitalPinToInterrupt(VOLUME_SWITCH), handleSwitchToggle, CHANGE);
        // useHighVolume is read by loadConfig to set initial volume based on switch state
        useHighVolume = digitalRead(VOLUME_SWITCH) == HIGH;
    }

    if (!SPIFFS.begin(true)) {
        Serial.printf("An error occurred while mounting SPIFFS\n");
        return;
    }
    Serial.printf("SPIFFS mounted successfully\n");
    // load config before setting up button interrupt to account button enable config
    loadConfig();

    if (enableButton && BUTTON >= 0) {
        pinMode(BUTTON, INPUT_PULLUP);
        attachInterrupt(digitalPinToInterrupt(BUTTON), handleButtonPress, FALLING);
    }

    xTaskCreatePinnedToCore(lt, "OtherTasks", 8192, NULL, 1, NULL, 0);
}

void loop() {}

void lt(void *pvParameters) {
    while (1) {
        if (Serial.available()) {
            String cmd = readSerialInput(Serial);
            handleCommand(cmd);
        }
        if (btSerial.available()) {
            String cmd = readSerialInput(btSerial);
            handleCommand(cmd);
        }
        if (buttonPressed && enableButton) {
            buttonPressed = false;
            if (isPlaying) {
                a2dpSink.pause();
                mute();
                serialPrintf("Paused playback\n");
                isPlaying = false;
            } else {
                a2dpSink.play();
                unmute();
                serialPrintf("Resumed playback\n");
                isPlaying = true;
            }
        }
        if (switchChanged) {
            switchChanged = false;
            useHighVolume = digitalRead(VOLUME_SWITCH) == HIGH;
            setVolume();
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void IRAM_ATTR handleButtonPress() {
    static unsigned long lastPressTime = 0;
    unsigned long currentTime = millis();

    if (currentTime - lastPressTime > BUTTON_DEBOUNCE_MS) {
        // set flag
        buttonPressed = true;
        lastPressTime = currentTime;
    }
}

void IRAM_ATTR handleSwitchToggle() {
    static unsigned long lastToggleTime = 0;
    unsigned long currentTime = millis();

    if (currentTime - lastToggleTime > BUTTON_DEBOUNCE_MS) {
        switchChanged = true;
        lastToggleTime = currentTime;
        // volume changed in lt() task
    }
}

void setupA2DP() {
    auto cfg = out.defaultConfig(TX_MODE);
    cfg.sample_rate = 44100;
    cfg.bits_per_sample = 16;
    cfg.channels = 2;
    cfg.pin_bck = I2S_BCLK;
    cfg.pin_ws = I2S_WS;
    cfg.pin_data = I2S_DATA_OUT;
    cfg.use_apll = true;
    cfg.buffer_count = 8;
    cfg.buffer_size = 512;
    out.begin(cfg);

    a2dpSink.set_auto_reconnect(true, 300);
    a2dpSink.set_on_connection_state_changed(onConnectionChanged);
    a2dpSink.set_on_audio_state_changed(onAudioStateChanged);

    a2dpSink.set_task_core(1);
    a2dpSink.start(BT_NAME);
    Serial.println("A2DP started");
}

void onAudioStateChanged(esp_a2d_audio_state_t state, void*) {
    switch (state) {
        case ESP_A2D_AUDIO_STATE_STARTED:
            isPlaying = true;
            unmute();
            break;

        case ESP_A2D_AUDIO_STATE_REMOTE_SUSPEND:
        case ESP_A2D_AUDIO_STATE_STOPPED:
            isPlaying = false;
            mute();
            break;
    }
}

void onConnectionChanged(esp_a2d_connection_state_t state, void*) {
    if (state != ESP_A2D_CONNECTION_STATE_CONNECTED) {
        isPlaying = false;
        mute();
    }
}

void onBluetoothSerialConnection(esp_spp_cb_event_t event, esp_spp_cb_param_t* param) {
    if (event == ESP_SPP_SRV_OPEN_EVT) { // Triggered when a device connects
        Serial.println("BluetoothSerial: Device connected.");
        btSerial.println("Connected!");
    } else if (event == ESP_SPP_CLOSE_EVT) { // Triggered when a device disconnects
        Serial.println("BluetoothSerial: Device disconnected.");
    }
}

String readSerialInput(Stream& serial) {
    static String buffer = "";
    while (serial.available()) {
        char c = serial.read();

        if (c == '\n') {  // Enter key
            String input = buffer;
            buffer = "";
            input.trim();
            return input;
        } else if (c == '\b' || c == 127) {  // Handle backspace (127 for some terminals)
            if (buffer.length() > 0) {
                buffer.remove(buffer.length() - 1);
                serial.print("\b \b");  // Erase last character from Serial Monitor
            }
        } else {
            buffer += c;
            serial.print(c);  // Echo character
        }
    }
    return "";
}

void handleCommand(String cmd) {
    cmd.trim();
    if (cmd.length() == 0) return;

    if (cmd.startsWith("r")) {
        serialPrintf("Restarting...\n");
        ESP.restart();
    } else if (cmd.startsWith("v")) {
        uint8_t current = useHighVolume ? highVolumePercent : lowVolumePercent;
        const char* highLow = useHighVolume ? "high" : "low";
        if (cmd.length() == 1) {
            serialPrintf("Current volume: %d%% (%s)\n", current, highLow);

            // check if actual volume is different from the saved value
            uint8_t actualVolume = volumeValueToPercent(a2dpSink.get_volume());
            // volume gets set to 0 when not playing -> ignore if not playing and actual volume is 0
            // also allow 1% difference due to rounding
            if ((actualVolume < current - 1 || actualVolume > current + 1) && (actualVolume != 0 || isPlaying && actualVolume == 0)) {
                serialPrintf("Warning: Actual volume is %d%%, which differs from the configured %s volume of %d%%. This is most likely a programming error, and should be reported or fixed.\n", actualVolume, highLow, current);
            }
            return;
        }
        char action = cmd.charAt(1);

        String volumeStr = cmd.substring(2);
        uint8_t vol = volumeStr.toInt();

        if (vol == 0 && volumeStr != "0") {
            serialPrintf("Invalid input! Please enter a valid integer.\n");
        } else {
            uint8_t newVolumePercent = current;
            switch (action) {
                case '.':
                    newVolumePercent = vol;
                    break;
                case '+':
                    newVolumePercent = std::min(current + vol, 100);
                    break;
                case '-':
                    newVolumePercent = std::max(current - vol, 0);
                    break;
                default:
                    serialPrintf("Invalid action! Use '.', '+', or '-'. Current volume: %d%% (%s)\n", current, highLow);
                    return;
            }
            if (useHighVolume) {
                highVolumePercent = newVolumePercent;
            } else {
                lowVolumePercent = newVolumePercent;
            }
            setVolume();
            serialPrintf("Set %s volume: %d%%\n", highLow, newVolumePercent);
        }
    } else if (cmd.startsWith("c")) {
        if (cmd.length() == 1) {
            // Print entire config file
            File configFile = SPIFFS.open(CONFIG_FILE, FILE_READ);
            if (!configFile) {
                serialPrintf("Failed to open config file for reading\n");
                return;
            }
            serialPrintf("\nCurrent config:\n");
            while (configFile.available()) {
                String line = configFile.readStringUntil('\n');
                serialPrintf("%s\n", line.c_str());
            }
            configFile.close();
            return;
        } else if (cmd.length() == 2) {
            loadConfig();
            serialPrintf("Config reloaded from file.\n");
            return;
        }

        String configLine = cmd.substring(2);
        // key-value are generally separated by . in cmds, but support = too
        int valueSeparatorIndex = configLine.indexOf('.');
        if (valueSeparatorIndex == -1) valueSeparatorIndex = configLine.indexOf('=');

        String key = configLine.substring(0, valueSeparatorIndex == -1 ? configLine.length() : valueSeparatorIndex);
        key.trim();

        if (valueSeparatorIndex == -1) {
            // No value present -> read existing value
            File configFile = SPIFFS.open(CONFIG_FILE, FILE_READ);
            if (!configFile) {
                serialPrintf("Failed to open config file for reading\n");
                return;
            }
            String line;
            while (configFile.available()) {
                line = configFile.readStringUntil('\n');
                line.trim();
                if (line.length() == 0 || line.startsWith("#")) continue; // Skip empty lines and comments
                
                int lineEqualsIndex = line.indexOf('=');
                if (lineEqualsIndex == -1) continue; // Skip invalid lines
                String lineKey = line.substring(0, lineEqualsIndex);
                lineKey.trim();

                if (lineKey == key) {
                    String value = line.substring(lineEqualsIndex + 1);
                    value.trim();
                    serialPrintf("Config %s: %s\n", key.c_str(), value.c_str());
                    configFile.close();
                    return;
                }
            }

            configFile.close();
            serialPrintf("Config %s not found\n", key.c_str());
            return;
        }

        // set new value
        String value = configLine.substring(valueSeparatorIndex + 1);
        value.trim();
        setConfig(key, value);
        serialPrintf("Set config %s to %s. Some values may require a restart to take effect, or running `c.` to reload the config.\n", key.c_str(), value.c_str());
    } else {
        serialPrintf("Unknown command: %s\n", cmd);
    }
}

template <typename... Args>
void serialPrintf(const char* s, Args... args) {
    Serial.printf(s, args...);
    btSerial.printf(s, args...);
}

void loadConfig() {
    File configFile = SPIFFS.open(CONFIG_FILE, FILE_READ);
    if (!configFile) {
        serialPrintf("Failed to open config file for reading, using default settings.\n");
        // Set default values if the config file doesn't exist
        highVolumePercent = DEFAULT_VOLUME_HIGH_PERCENT;
        lowVolumePercent = DEFAULT_VOLUME_LOW_PERCENT;
        setVolume();

        enableButton = DEFAULT_BUTTON_ENABLE;
        return;
    }

    configFile.seek(0); // Ensure we're at the beginning of the file

    String line;
    while (configFile.available()) {
        line = configFile.readStringUntil('\n');
        line.trim();
        if (line.length() == 0 || line.startsWith("#")) continue; // Skip empty lines and comments
        
        int lineEqualsIndex = line.indexOf('=');
        if (lineEqualsIndex == -1) continue; // Skip invalid lines
        String key = line.substring(0, lineEqualsIndex);
        key.trim();
        String value = line.substring(lineEqualsIndex + 1);
        value.trim();

        if (key == "vh") {
            highVolumePercent = value.toInt();
            serialPrintf("Loaded high volume: %d%%\n", highVolumePercent);
        } else if (key == "vl") {
            lowVolumePercent = value.toInt();
            serialPrintf("Loaded low volume: %d%%\n", lowVolumePercent);
        } else if (key == "m") {
            // Handle mode if needed
        } else if (key == "s") {
            // Handle SSID if needed
        } else if (key == "p") {
            // Handle password if needed
        } else if (key == "b") {
            enableButton = (value == "1");
            serialPrintf("Loaded button enable: %s\n", enableButton ? "true" : "false");
        } else {
            serialPrintf("Unknown config key: %s\n", key.c_str());
        }
    }

    setVolume();
    configFile.close();
}

void setConfig(String key, String value) {
    File configFile = SPIFFS.open(CONFIG_FILE, FILE_READ);
    if (!configFile) {
        serialPrintf("Failed to open config file for reading\n");
        return;
    }

    String newConfig = "";
    bool keyFound = false;

    while (configFile.available()) {
        String line = configFile.readStringUntil('\n');
        line.trim();
        if (line.length() == 0 || line.startsWith("#")) {
            newConfig += line + "\n";
            continue; // Skip empty lines and comments
        }

        int equalsIndex = line.indexOf('=');
        if (equalsIndex == -1) {
            newConfig += line + "\n"; // Invalid line, keep it as is
            continue;
        }
        String currentKey = line.substring(0, equalsIndex);
        if (currentKey == key) {
            newConfig += key + "=" + value + "\n";
            keyFound = true;
        } else {
            newConfig += line + "\n";
        }
    }

    if (!keyFound) {
        serialPrintf("Key %s not found in config, adding it.\n", key.c_str());
        newConfig += key + "=" + value + "\n";
    }

    // Reopen the file in write mode to overwrite with new config
    configFile.close();
    configFile = SPIFFS.open(CONFIG_FILE, FILE_WRITE);
    if (configFile) {
        configFile.print(newConfig);
        configFile.close();
    } else {
        serialPrintf("Failed to open config file for writing\n");
    }

    // apply certain configs
    if (key.startsWith("v")) {
        setVolume();
    }
}

void mute(bool setVol) {
    if (MUTE >= 0) digitalWrite(MUTE, HIGH);
    if (setVol) a2dpSink.set_volume(0);
}

void unmute(bool setVol) {
    if (MUTE >= 0) digitalWrite(MUTE, LOW);
    if (setVol) setVolume();
}

/**
 * Set volume based on the current state of useHighVolume.
 */
void setVolume() {
    uint8_t v = useHighVolume ? highVolumePercent : lowVolumePercent;
    uint8_t value = volumePercentToValue(v);
    a2dpSink.set_volume(value);
    serialPrintf("Set volume to %d%% (%s)\n", v, useHighVolume ? "high" : "low");
}

uint8_t volumePercentToValue(uint8_t percent) {
    return percent * 127 / 100;
}

uint8_t volumeValueToPercent(uint8_t value) {
    return value * 100 / 127;
}