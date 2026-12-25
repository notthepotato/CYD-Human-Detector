# User manual

The detector uses radar to show where people are in front of it: up to 3 at once, out to about 26 ft (8 m). It has no camera and no microphone. [One-page quick-start card to print](quick-start.pdf)

> **It's not a safety, security or medical device.** It can miss someone who is sitting very still, and it can show people who aren't there. It doesn't measure heartbeats. Don't rely on it to protect anyone.

## Setting it up

1. **Put it somewhere solid**, about chest height, with the radar side facing the area to watch. Nothing metal in front of it. Keep it at least 8 inches (20 cm) from people while it's on.
2. **Plug it in** to a 5 V supply rated 1 A or more.
3. **Tap the four crosses** that show up on the screen. A fingernail or a stylus works best.
4. **Choose your settings** on the *Quick setup* page, then tap **Done**. Check that **Radar** says OK.

![Quick setup page](images/quick-setup.png)

## Reading the screen

![Radar screen with three people](images/radar-3-people.png)

| You see | It means |
|---|---|
| A numbered dot | A person. The bottom edge of the fan is the detector; higher up is farther away. |
| **Red** dot | Close enough to set off the alert |
| **Amber** dot | Seen, but too far away for the alert |
| Dim, hollow ring | It just lost sight of them |
| **CLEAR / PERSON / 2 HERE** | How many people are setting off the alert |
| **NO RADAR** | The radar isn't answering. Unplug the detector for 10 seconds; if it stays, check its cable. |

- **Tap a person** to see how far away they are. If it's really a fan or a curtain, choose **Ignore spot**.
- **Double-tap** the radar to turn trails on or off.
- **The gear** at the top right opens the settings.

## Using your phone

1. On the detector: gear › **Wi-Fi**, and switch Wi-Fi to **Hotspot**.
2. Open **Join from your phone** and point your phone's camera at the code.
3. The app opens by itself. If it doesn't, open `http://192.168.4.1` in the browser.

### On your home Wi-Fi

1. In the app, open the **Wi-Fi** tab, tap **Find networks**, pick yours and type its password. This also sets the detector's time zone to your phone's.
2. When it says **Connected**, put your phone back on your home Wi-Fi. The detector's hotspot turns off after 2 minutes.
3. On the detector: gear › **Wi-Fi** › **Open on your phone**, and scan the code. That opens the app without typing anything.

![The code that opens the app, and the password](images/web-qr.png)

Without the code: open `http://humandetector.local` and type the password that's next to the code. Your phone stays logged in.

**Prefer your own password?** In the app: Settings › Network › **Your own password**. Forgotten it? On the detector: gear › Wi-Fi › **New password**. Phones then need the new one.

## Common changes

| I want | Do this |
|---|---|
| To be alerted only when someone is close | Gear › Alerts & LED › **Alert distance** |
| To watch only a doorway | Gear › Zones: draw one there, and set its type to **Alert** |
| No beeps | Gear › Alerts & LED › **Beeps**: Off |
| No beeps at night | Gear › Alerts & LED › **Quiet hours** (needs home Wi-Fi) |
| A darker screen when nobody's there | Gear › Display › **Dim when idle** |
| Fewer false people | Gear › Filtering › **Filter level**: High |

## If something's wrong

| Problem | Try |
|---|---|
| It shows people who aren't there | Tap the dot, **Ignore spot**. Or run gear › **Field calibration**, which takes a few minutes. |
| Someone sitting still disappears | Gear › Detection › raise the **Hold time** |
| Left and right are swapped | Gear › Detection › **Swap left/right** |
| Taps land in the wrong place | Hold the **BOOT** button for 3 seconds, then tap the crosses again |
| Colors look like a photo negative | Press **BOOT** briefly on the radar screen |
| It says **Power dipped** | Use a better cable and a stronger supply |
| The phone can't find it | Gear › Wi-Fi › **Open on your phone**, and scan the code. The phone must be on the same Wi-Fi. |
| The app asks for a password | It's on the detector's screen: gear › Wi-Fi › **Open on your phone**. Your own one, if you set one. Forgotten? Gear › Wi-Fi › **New password**. |
| The time is wrong | In the app: Settings › Network › **Time zone**. The detector needs home Wi-Fi to know the time. |
| Start over | Gear › System › **Reset all settings** |

## Updating

Open the app's **Update** tab, choose the update file and tap **Install**. Leave it plugged in. If the new version doesn't work, the detector goes back to the old one by itself.

## Privacy

Everything stays on the detector and your own network: no account and no cloud. With an SD card in, it keeps a list of when someone came and went, but not who. It can sense people through some walls, so only use it where you're allowed to.

More detail on everything: [README](../README.md).

The software inside includes open-source work. Its licenses: [THIRD-PARTY-LICENSES.txt](THIRD-PARTY-LICENSES.txt).
