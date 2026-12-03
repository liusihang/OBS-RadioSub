# OBS RadioSub worker

The GameSub recognition and VASR worker code in this directory was adapted
from the Veyra GameSub integration at revision `dee2355fe9736735de5cb9fd2e4fad70d89eff97`. The worker source is
licensed under the GNU General Public License, version 3 only; see
[`LICENSE-Veyra`](LICENSE-Veyra). The OBS adaptation adds the host clock
handshake, library directory selection and a dedicated executable, and turns
off the optional HTTP browser mirror by default.

`gamesub/vendor/landmark.py` and `gamesub/vendor/stft.py` are adapted from
[audfprint](https://github.com/dpwe/audfprint), copyright 2014–2015 Dan Ellis,
Columbia University, and Google, under the MIT
[`LICENSE-audfprint`](gamesub/vendor/LICENSE-audfprint).
