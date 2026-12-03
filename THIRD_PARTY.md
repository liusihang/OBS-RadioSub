# Third-party source and runtime

- The build system starts from [obsproject/obs-plugintemplate](https://github.com/obsproject/obs-plugintemplate), GPL-2.0-or-later. The independent plugin and adapted GameSub backend are distributed under GPL-3.0-only; see `LICENSE`.
- The fingerprinting, overlap verification, continuous tracker and cue hold policy were adapted from [Veyra RadioSub](https://github.com/liusihang/Veyra-RadioSub), upstream PR revision `dee2355fe9736735de5cb9fd2e4fad70d89eff97`, GPL-3.0-only. Native caption dimensions and colors follow that integration. See `backend/NOTICE.md`.
- The spectral landmark implementation is adapted from Dan Ellis's [audfprint](https://github.com/dpwe/audfprint), MIT. Its license is preserved in `backend/gamesub/vendor/LICENSE-audfprint`.
- OBS Studio/libobs is supplied by the user's OBS installation. The plugin links to the official OBS SDK and OBS's Qt 6 libraries; it does not replace OBS or install a second Qt build into OBS.
- The isolated worker package contains CPython, NumPy, SciPy and the PyInstaller bootloader. Their license notices are retained inside the worker `_internal` tree.

The repository and plugin packages contain no game archives, original recordings, dialogue corpora, or user subtitle databases. A separately obtained compatible database is selected locally.
