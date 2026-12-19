<p align="center">
  <img src="media/cover.svg" width="100%" alt="S.T.A.L.K.E.R. Call of Pripyat VR · Meta Quest · Alpha 1">
</p>

<p align="center">
  <a href="https://github.com/zondy1i/stalker-cop-vr-quest/releases/download/v0.1.0-alpha.1/CoPVR-Quest-Alpha1.apk"><strong>Download APK</strong></a>　·　
  <a href="https://github.com/zondy1i/stalker-cop-vr-quest/releases"><strong>Releases</strong></a>　·　
  <a href="#installation">Installation</a>　·　
  <a href="https://github.com/zondy1i/stalker-cop-vr-quest/issues/new?template=bug-en.yml"><strong>Report a bug</strong></a>　·　
  <a href="https://discord.gg/52fakfHnxc"><strong>Discord</strong></a>　·　
  <a href="BUILDING.md">Build from source</a>　·　
  <a href="README.ru.md">Русский</a>
</p>
<!-- support -->
<p align="center">
  <a href="https://app.lava.top/products/82c5659e-db9f-45ee-a431-c29c0f8c1c79/d37f6819-a0d0-4ed1-a112-ca40487f87c5?currency=USD"><img src="media/support-lava-en.svg" width="216" height="56" alt="Buy me a coffee · LAVA.TOP  /  USD · EUR"></a> &nbsp;
  <a href="https://boosty.to/zondybtw/donate"><img src="media/support-boosty-en.svg" width="216" height="56" alt="Support in rubles · BOOSTY  /  RUB"></a>
  <br>
  <em>Donations support my work on VR mods. All builds are free.</em>
</p>
<!-- /support -->

# Call of Pripyat VR for Meta Quest

**Original Quest VR port by**　[github.com/zondy1i](https://github.com/zondy1i) · [t.me/zondybtw](https://t.me/zondybtw)

Explore the Zone in standalone VR. Check the PDA on your forearm, draw a weapon from your belt and reload it with your own hands. The game runs on your Quest. Once setup is complete, you can unplug the USB cable.

**Alpha 1** is an early test build. Expect frame drops, freezes, visual glitches and occasional crashes. I’ve tested on **Quest 3S**. Reports from other Quest models are especially helpful.

> **Found a bug?** Please report it in [GitHub Issues](https://github.com/zondy1i/stalker-cop-vr-quest/issues), even if we’ve already talked about it on Discord. I work on this in my spare time and will fix what I can, when I can. I can’t promise a timeline for individual fixes.

## Known issues

- **Critical** · [Manual saves](https://github.com/zondy1i/stalker-cop-vr-quest/issues/1) — The virtual keyboard may fail to open when naming a new save, blocking manual saving.
- **Critical** · [Death screen](https://github.com/zondy1i/stalker-cop-vr-quest/issues/2) — The game asks for Space. A tester couldn’t return to the menu using Quest controllers.
- **Medium** · [Arm movement](https://github.com/zondy1i/stalker-cop-vr-quest/issues/3) — The virtual elbows bend only when the controllers are very close to the body, making the watch and PDA hard to read.
- **Dropped magazines.** A tester couldn’t pick up a magazine after dropping it on the ground. They couldn’t find a way to crouch or grab it from a distance.
- **Water rendering.** With certain rendering settings, water is visible only in the left eye.

## Installation

You’ll need your own PC installation of **S.T.A.L.K.E.R. Call of Pripyat 1.6.02** and the **Quest APK**. The APK includes the VR files. The original game files come from your PC.

1. **[Download CoPVR-Quest-Alpha1.apk](https://github.com/zondy1i/stalker-cop-vr-quest/releases/download/v0.1.0-alpha.1/CoPVR-Quest-Alpha1.apk)** to your computer. On the [Alpha 1 release page](https://github.com/zondy1i/stalker-cop-vr-quest/releases/tag/v0.1.0-alpha.1), scroll down to **Assets**, expand the list and click **CoPVR-Quest-Alpha1.apk**. The **Source code** archives are for developers only.
2. **Install the APK on your Quest.** Select the downloaded `CoPVR-Quest-Alpha1.apk` in SideQuest or your preferred APK installer. Leave the file intact.
3. **Copy the game folder.** Connect the headset to your PC by USB and allow file transfers. Copy the entire installed game folder to the top level of the headset’s internal shared storage or into `Download`. Keep its original name.
4. **Open the launcher.** In your Quest library, open **Unknown Sources → S.T.A.L.K.E.R. CoP VR**. Select **Allow access**, grant access to all files, then return to the launcher.
5. **Press Play in VR.** If the game wasn’t detected, select **Choose folder** and pick the folder that contains `fsgame.ltx`, `resources` and `levels`. The launcher installs the VR files automatically on first launch.

<details>
<summary><strong>See the launcher and a gameplay screenshot</strong></summary>

![English launcher with graphics presets, turning, refresh rate and ASW](media/launcher-en.png)

<p align="center">
  <img src="media/quest-gameplay.jpg" width="540" alt="First-person view of the road through the Zone with the wristwatch and PDA visible">
  <br><em>On-headset capture from a development build.</em>
</p>
</details>

## First session

| Where | What to try |
| --- | --- |
| **Launcher** | Start with **Balanced**, **72 Hz** and **ASW on**. Switch to **Performance** if the game struggles in open areas. |
| **Turning** | Choose **Snap 30°** or **Smooth**. Try snap turning first if smooth rotation feels uncomfortable. |
| **In the game → Options → Game** | Try left-handed controls, mirror your pouches or weapons, and choose whether items return to their slots automatically. |
| **Language** | Choose **System**, **Русский** or **English**. In-game text follows your choice when available. Voice acting depends on the voice packs in your game folder. |

## Testing and bug reports

Please [search existing issues](https://github.com/zondy1i/stalker-cop-vr-quest/issues?q=is%3Aissue) before [opening a report](https://github.com/zondy1i/stalker-cop-vr-quest/issues/new?template=bug-en.yml). If someone already reported the same problem, add your findings there. Use one issue per bug. English and Russian are both welcome.

- Tell me **where you were**, what you did just before the bug, what happened and how often you can reproduce it.
- Tell us **where you got the PC game files** (Steam, GOG, retail disc or another source). Include the game version if known, e.g. **GOG, 1.6.02**.
- Include your **Quest model, build, graphics preset, refresh rate and ASW setting**. For performance problems, mention the area and any FPS readings you have.
- Attach a **screenshot or short video** if possible. Some ASW artifacts only show up inside the headset. A description of what you saw and how you moved is useful too.

I’d particularly like feedback on two-handed grips during a sprint, reloading, reaching belt pouches, reading the PDA in motion, and saving and loading during quests.

## Development and credits

I’m shifting my focus to a PC VR mod for all three games in the trilogy — *Shadow of Chernobyl*, *Clear Sky* and *Call of Pripyat*. I’ll keep fixing Quest issues as time allows.

You’re welcome to use, change and share my work. Please credit me as the original author of the Quest VR port in your forks and builds and keep both links — [github.com/zondy1i](https://github.com/zondy1i) · [t.me/zondybtw](https://t.me/zondybtw). The [port terms](PORT-LICENSE.md) cover my contributions. The engine, third-party libraries and game content have their own terms.

This repository contains the Quest changes. The [build scripts](BUILDING.md) fetch the matching engine revision. Send fixes in a pull request to `main`. Contributors with write access can push fixes directly to the main repository. To join the team, message me on [Telegram](https://t.me/zondybtw) or drop by [Discord](https://discord.gg/52fakfHnxc). See [Contributing](CONTRIBUTING.md).

---

An unofficial community project built on [OpenXRay](https://github.com/OpenXRay/xray-16) and the [Android port](https://github.com/CWR-Ports/xray-16-mobile). S.T.A.L.K.E.R. was created by GSC Game World. This project is independent of GSC Game World. [OpenXRay notice](notices/OpenXRay.txt).
