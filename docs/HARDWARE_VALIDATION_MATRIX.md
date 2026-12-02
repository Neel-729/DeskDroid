# Hardware Validation Matrix

This matrix defines the on-hardware validation checklist for DeskDroid firmware. All entries must be verified with physical hardware before release.

## Display Subsystem (LCD)

| Test | Expected Behavior | Pass/Fail |
| --- | --- | --- |
| Boot animation | ESP32 displays version banner and boot sequence within 2s of power-on | |
| Clock display | Shows current time, date, and scrolling quotes when enabled | |
| UI rendering | All menu screens render correctly within 50ms update interval | |
| Backlight control | Backlight toggles on/off according to settings | |
| LCD caching | Only changed character runs are written to minimize I2C traffic | |

## Input Subsystem (Encoder)

| Test | Expected Behavior | Pass/Fail |
| --- | --- | --- |
| Rotation clockwise | Cycles forward through menu items with proper debounce | |
| Rotation counter-clockwise | Cycles backward through menu items | |
| Single click | Selects item or advances edit field (25ms debounce) | |
| Double click | Commits/exits current level (180ms arbitration window) | |
| Long press | Returns to Clock screen (1000ms hold detection) | |

## RTC Subsystem (DS1307)

| Test | Expected Behavior | Pass/Fail |
| --- | --- | --- |
| Initialization | RTC is detected and time loaded within setup | |
| Error handling | Displays "RTC ERROR" if DS1307 is unresponsive | |
| Time adjustment | Settings > Adjust Time correctly updates DS1307 registers | |
| Date adjustment | Settings > Adjust Date correctly updates DS1307 registers | |
| Persistence | Time/date survives power cycle when RTC battery is present | |

## Lighting Subsystem (NeoPixel)

| Test | Expected Behavior | Pass/Fail |
| --- | --- | --- |
| SOLID mode | Displays static RGB color matching settings | |
| BREATHING mode | Smoothly fades brightness up and down | |
| RAINBOW mode | Cycles through full hue spectrum | |
| AMBIENT mode | Dynamic ambient effect runs at configured interval | |
| OFF mode | All pixels cleared to black | |
| Brightness control | LED brightness slider adjusts output level correctly | |
| Auto schedule | Lights turn on/off according to configured schedule | |

## Relay Subsystem

| Test | Expected Behavior | Pass/Fail |
| --- | --- | --- |
| Relay 1 | Toggles on/off through Settings menu | |
| Relay 2 | Toggles on/off through Settings menu | |
| Relay 3 | Toggles on/off through Settings menu | |
| Relay 4 | Toggles on/off through Settings menu | |
| Persistence | Relay states survive ESP32 reboot (stored in NVS) | |
| Active low | Outputs are driven LOW when activated | |

## Audio Subsystem (Buzzer)

| Test | Expected Behavior | Pass/Fail |
| --- | --- | --- |
| Encoder feedback | Click events produce short beep when enabled | |
| Timer alarm | Timer completion triggers repeating beep pattern | |
| Reminder alarm | Due reminder triggers repeating beep pattern for up to 60s | |
| Buzzer enable/disable | Settings toggle correctly enables/disables audio | |

## Timer Subsystem

| Test | Expected Behavior | Pass/Fail |
| --- | --- | --- |
| Countdown | Timer counts down correctly from set duration | |
| Pause/resume | Pause button stops countdown, resume continues | |
| Edit mode | Hours/minutes/seconds fields editable via rotation | |
| Completion alarm | Triggers buzzer when countdown reaches zero | |
| Reset | Double click resets timer to zero | |

## Stopwatch Subsystem

| Test | Expected Behavior | Pass/Fail |
| --- | --- | --- |
| Start | Stopwatch begins counting on first click | |
| Pause | Click pauses stopwatch at current value | |
| Resume | Click resumes from paused value | |
| Reset | Double click resets stopwatch to zero | |

## Reminders Subsystem

| Test | Expected Behavior | Pass/Fail |
| --- | --- | --- |
| Create reminder | All five reminder slots configurable with hour/minute | |
| Triggering | Reminder alarm activates at configured time | |
| Dismissal | Any encoder input stops active reminder alarm | |
| Persistence | Reminder settings survive ESP32 reboot | |

## Inter-Chip Sync Subsystem (UART)

| Test | Expected Behavior | Pass/Fail |
| --- | --- | --- |
| Boot handshake | ESP8266 sends <BOOT_READY> within 1s of power-on | |
| Full sync | ESP32 sends FULL_SYNC after receiving BOOT_READY | |
| SYNC_OK | ESP8266 responds with SYNC_OK confirming relay state | |
| LED ACK | SET_LED_STATE receives ACK_SUCCESS within 750ms | |
| Heartbeat | Link remains alive with periodic PING/PONG exchange | |
| Recovery | Link recovers within 5s after temporary disconnect | |
| Retry logic | Failed LED state requests retry up to 3 times with backoff | |

## Persistence Subsystem (Preferences/NVS)

| Test | Expected Behavior | Pass/Fail |
| --- | --- | --- |
| Settings survive reboot | Backlight, LED mode, buzzer, quotes persist | |
| Reminders survive reboot | All five reminder slots retain configured times | |
| Relay states survive reboot | Four relay states restored from NVS | |
| Auto Return Home | Setting changes apply during session (note: not persistent yet) | |

## Known Limitations (Verified As-Designed)

- TTP229 touch controller pins are defined but only log transitions, no application actions
- Auto Return Home timeout is not persisted across reboots (in-memory only)
- Wi-Fi API exists but no connection UI or credentials workflow implemented
