# Contributing to the Quest port

For bug reports, [open an issue in English or Russian](https://github.com/zondy1i/stalker-cop-vr-quest/issues/new/choose). For conversation and group testing, [join Discord](https://discord.gg/52fakfHnxc).

1. Fork the repo, create a branch from `main` and follow [Building for Quest](BUILDING.md).
2. Edit the files in the repository. Keep changes focused on one fix. For changes to an upstream file that isn't here yet, copy the file from the prepared engine to the same relative path in the repository, edit it and stage it with `git add`.
3. Re-run `python tools/prepare.py` and rebuild. Describe how to reproduce the original bug and what you tested. For rendering changes, include headset model, refresh rate, graphics preset and ASW state. State clearly if you could only test on a PC.
4. Check the staged diff for private paths, credentials, signing files, game data and saves. Keep the [original author credit](PORT-LICENSE.md) and upstream notices.
5. Send a pull request to `main` and link the relevant issue. Please include screenshots or video for visible changes when possible.

Want to help maintain this port? Reach out via [Telegram](https://t.me/zondybtw) or [Discord](https://discord.gg/52fakfHnxc). Contributors with write access can push fixes directly to this repository. For larger changes, please discuss the approach in an issue first.
