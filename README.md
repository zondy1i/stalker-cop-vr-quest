<p align="center">
  <img src="media/cover.svg" width="100%" alt="S.T.A.L.K.E.R. Call of Pripyat VR · Meta Quest · Alpha 3">
</p>

<p align="center">
  <a href="https://github.com/zondy1i/stalker-cop-vr-quest/releases/download/v0.1.0-alpha.3/CoPVR-Quest-Alpha3.apk"><strong>Download APK</strong></a>　·　
  <a href="https://github.com/zondy1i/stalker-cop-vr-quest/releases"><strong>Releases</strong></a>　·　
  <a href="#installation">Installation</a>　·　
  <a href="#screenshots">Screenshots</a>　·　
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

Explore the Zone in standalone VR. Check the PDA on your forearm, draw a weapon from your belt and reload it with your own hands. The game runs on your Quest. You can download the game directly from Steam or GOG in the launcher.

> [!TIP]
> For the best experience on Quest, choose **Balanced**, set the refresh rate to **72 Hz** and turn **ASW on**.

**Alpha 3** is an early test build. Expect frame drops, freezes, visual glitches and occasional crashes. I tested earlier builds on **Quest 3S**. Reports from other Quest models are especially helpful.

> **Found a bug?** Please report it in [GitHub Issues](https://github.com/zondy1i/stalker-cop-vr-quest/issues), even if we’ve already talked about it on Discord. I work on this in my spare time and will fix what I can, when I can. I can’t promise a timeline for individual fixes.

## What’s new in Alpha 3

- **Sprint** now toggles when you click the movement stick, even while standing still. After stopping, strafing or crouching, move forward again to resume sprinting. If you run out of stamina, sprinting resumes once you recover. The controller gives a short vibration when you toggle sprint.
- **Ladders** are easier to climb. Squeeze the grip near a rung and pull your hand down. You now have a little extra time to switch hands. Keep pulling near the top and the game will gently lift you onto a clear landing ahead or to the side.
- **Doors** are easier to open and close. If you aim slightly past the edge of a door, the game helps you select it. Interaction range is unchanged.
- **Bloodsucker** grabs no longer force the camera to turn or sway. If a previous attack left your horizon tilted, load your existing save in Alpha 3. The game will level the camera automatically. No need to start over.
- **Stereo rendering** for water, rain, fire and fences has changed for each eye. If an effect or object still appears in only one eye, please include your Quest model, in-game location and graphics settings in your report.

Special thanks to [@TomasGameDev](https://github.com/TomasGameDev) for the detailed [report in #4](https://github.com/zondy1i/stalker-cop-vr-quest/issues/4) and for supporting the project with a donation! ❤️

## Known issues

- [Issue #4](https://github.com/zondy1i/stalker-cop-vr-quest/issues/4) remains open for feedback on flashlight controls, medkit use and virtual hand size.
- **Medium** · Arm movement — The virtual elbows bend only when the controllers are very close to the body, making the watch and PDA hard to read.

## Installation

You need the **[Alpha 3 APK](https://github.com/zondy1i/stalker-cop-vr-quest/releases/download/v0.1.0-alpha.3/CoPVR-Quest-Alpha3.apk)** and your own copy of **S.T.A.L.K.E.R. Call of Pripyat 1.6.02** (classic edition). The APK includes the VR files. The original game files are installed separately.

1. **Install the APK** on Quest with SideQuest or another APK installer. If you’re updating from Alpha 1 or Alpha 2, install over the existing app and keep your game folder.
2. Open **Unknown Sources → S.T.A.L.K.E.R. CoP VR** in your Quest library. Select **Allow access**, grant file access and return to the launcher.
3. **Choose where to get the game files.** If the launcher already shows your game folder, skip to step 4.

   - **Directly on Quest** — Under **Install from library**, choose **Steam** or **GOG**. Select **Install or verify game**, sign in to the account that owns the classic edition and choose a voice language. Keep the launcher open until it selects the downloaded game folder.
   - **From a PC** — Connect Quest by USB and allow file transfers. Copy the complete game folder to the top level of internal storage or into `Download`. If needed, use **Choose folder** to select the folder containing `fsgame.ltx`, `resources` and `levels`.

4. Select **Play in VR**. The launcher installs the VR files automatically.

## First session

| Where | What to try |
| --- | --- |
| **Launcher** | If the frame rate drops in open areas, switch from **Balanced** to **Performance**. |
| **Turning** | Choose **Snap 30°** or **Smooth**. Try snap turning first if smooth rotation feels uncomfortable. |
| **In the game → Options → Game** | Try left-handed controls, mirror your pouches or weapons, and choose whether items return to their slots automatically. |
| **Language** | Use **Text & voices** to choose game text and an installed voice language separately. To download another language, select your store and choose **Add a voice pack only**. |

## Screenshots

<p align="center">
  <a href="media/quest-rifle.jpg"><img src="media/quest-rifle.jpg" width="49%" alt="Holding a rifle with both hands among the pines"></a>
  <a href="media/quest-zone.jpg"><img src="media/quest-zone.jpg" width="49%" alt="An abandoned building with cranes on the horizon"></a>
  <br>
  <a href="media/quest-watch.jpg"><img src="media/quest-watch.jpg" width="49%" alt="Checking the digital watch on the left wrist"></a>
  <a href="media/quest-sights.jpg"><img src="media/quest-sights.jpg" width="49%" alt="Aiming down iron sights on a forest road"></a>
</p>

## Testing and bug reports

Please [search existing issues](https://github.com/zondy1i/stalker-cop-vr-quest/issues?q=is%3Aissue) before [opening a report](https://github.com/zondy1i/stalker-cop-vr-quest/issues/new?template=bug-en.yml). If someone already reported the same problem, add your findings there. Use one issue per bug. English and Russian are both welcome.

- Tell me **where you were**, what you did just before the bug, what happened and how often you can reproduce it.
- Tell us how you installed the game (Steam or GOG on Quest, or a copy from a PC) and the game version if known.
- Include your **Quest model, build, graphics preset, refresh rate and ASW setting**. For performance problems, mention the area and any FPS readings you have.
- Attach a **screenshot or short video** if possible. Some ASW artifacts only show up inside the headset. A description of what you saw and how you moved is useful too.

I’d particularly like feedback on two-handed grips during a sprint, reloading, reaching belt pouches, reading the PDA in motion, and saving and loading during quests.

## Development and credits

I’m shifting my focus to a PC VR mod for all three games in the trilogy — *Shadow of Chernobyl*, *Clear Sky* and *Call of Pripyat*. I’ll keep fixing Quest issues as time allows.

You’re welcome to use, change and share my work. Please credit me as the original author of the Quest VR port in your forks and builds and keep both links — [github.com/zondy1i](https://github.com/zondy1i) · [t.me/zondybtw](https://t.me/zondybtw). The [port terms](PORT-LICENSE.md) cover my contributions. The engine, third-party libraries and game content have their own terms.

This repository contains the Quest changes. The [build scripts](BUILDING.md) fetch the matching engine revision. Send fixes in a pull request to `main`. Contributors with write access can push fixes directly to the main repository. To join the team, message me on [Telegram](https://t.me/zondybtw) or drop by [Discord](https://discord.gg/52fakfHnxc). See [Contributing](CONTRIBUTING.md).

---

An unofficial community project built on [OpenXRay](https://github.com/OpenXRay/xray-16) and the [Android port](https://github.com/CWR-Ports/xray-16-mobile). S.T.A.L.K.E.R. was created by GSC Game World. This project is independent of GSC Game World. [OpenXRay notice](notices/OpenXRay.txt).
