# AudioReceiver

An ESP32 A2DP Bluetooth Audio receiver, outputting to I2S.  
Mostly intended for personal usage but yea  
Works for the original esp32, idk about other versions.  
I use it with an Adafruit UDA1334.

Features, in addition to bluetooth audio:
- Controlling volume via Bluetooth Serial
- Button to play/pause from the ESP device
- Easily switch between set high/low volume values with a hardware switch

Depends on [ESP32-A2DP](https://github.com/pschatzmann/ESP32-A2DP) and [AudioTools](https://github.com/pschatzmann/arduino-audio-tools) (set in [platformio.ini](platformio.ini).)

## Installation & Usage

```bash
git clone https://github.com/Amelith/AudioReceiver.git
cd AudioReceiver
```

Get [PlatformIO](https://platformio.org/).  

Configure Bluetooth name, default volume and I2S/Button/Switch pins in [src/config.h](src/config.h). Defaults are listed there.  
You can also change the volume without re-flashing new default values by using BluetoothSerial, either until device restart or permanently.  
To permanently configure settings, you need to flash a config file:
- Create `data/config.ini` (or whatever name you specified in [config.h](src/config.h); needs to be within the `data/` directory within the project root)
- Write default configuration. Example:
```ini
## volume
# high volume
vh=85
# low volume
vl=15

# button enable
b=1
# mode (either bluetooth or wifi) (currently unused)
m=bluetooth
# ssid (currently unused)
s=MyWifiSSID
# password (currently unused)
p=MyWiFiPassword
```
- After creating the config file, run "Build Filesystem Image" in PlatformIO or `platformio run --target buildfs --environment esp32dev`  
- Flash the image to ESP using "Upload Filesystem Image" or `platformio run --target uploadfs --environment esp32dev`  

Replace esp32dev with whatever device you're using (specified in [platformio.ini](platformio.ini); see a full list of boards PIO supports along with their board ID [here](https://docs.platformio.org/en/latest/boards/index.html)).  
(Keys can be characters or strings; it's just mostly single characters here because initially the system only supported single character config keys.)

### Flashing the program using PlatformIO
Plug the ESP32 into the system.  
Flash the program with one of those two methods:
- Open the PlatformIO menu (vscode: left sidebar) and click "Upload" or "Upload and monitor"
- Run `platformio run --target upload` or `platformio run --target upload --target monitor` (Make sure the platformio binary is in PATH, or use the full path)

WiFi mode (using WiFi for communication instead of BTSerial) may be supported at one point in the future, although currently the config options are useless.  

### BluetoothSerial Commands

There's BTSerial Terminals available on the Play Store if you don't want to build your own app for it.  
The same commands are also accepted via UART Serial.  
Responses are sent to both UART and BTSerial regardless of where the command was sent (some debug logs on startup are only sent to UART).  
Commands are terminated with a newline (`\n`).

- `r` - Restart the device _(uses `ESP.restart()`)_

- `v` - Print current volume
- `v.<value>` - Set volume to specified value (Integer from 0-100)
- `v+<value>` - Increase volume by value
- `v-<value>` - Decrease volume by value

- `c` - Print entire config file
- `c.` - Reload config from file without restart
- `c.<option>` - Print specific config option
- `c.<option>.<value>` - Change specific config option value
Possible config options are listed above in the example config.ini.

Runtime configuration values are only updated after a device restart, unless `c.` is run.  
Writing an unknown configuration value adds it to the file (but the file needs to exist before writing).

Examples:
```
v       // read current effective volume
v.60    // set to 60%
v+10    // add 10% (now 70%)

c       // print entire config
c.vh    // read default high volume (not the temporary value set via `v.`-commands)
c.vl.80 // set default low volume to 80
```

#### Volume switch
You can switch between high/low volume using a hardware switch. (I use the audio receiver with different speakers that require different volumes; this simplifies switching between them.)  
Set the switch pin to to -1 to disable (in which case only high volume is used. The config key is still `vh` and `vl` is ignored.)  
When setting a new volume using `v.`-commands, the current selected mode is updated (meaning low can be bigger than high; it's not actually enforced).  
On startup, the selected volume depends on the switch state.  


<sub>Note: Depending on your "Disable absolute volume" setting in Android's developer options, any volume modifications might just change the volume your phone is set to.</sub>