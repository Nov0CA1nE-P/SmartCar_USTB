# Interview presentation

`index.html` is the default active interview presentation. It is a dependency-free local slide deck.

The older technical handbook remains at `../docs/interview-showcase/index.html` and is linked as study mode.

The deck uses a public-safe telemetry derivative from the local Windows archive. The original binary, ROI recordings and `E:\VibeCoding\projects\AICar\夺冠录像.mp4` stay outside the public repository. Use the evidence slide's local file picker to show reviewed media during the interview.

Talk tracks and the evidence checklist are in `../docs/interview-presentation-talk-track.md` and `../docs/interview-evidence-checklist.md`. The full source navigation and study handbook remain in `../docs/interview-showcase/`.

## Mac pull and open

```sh
git clone --branch codex/interview-presentation https://github.com/Nov0CA1nE-P/SmartCar_USTB.git ~/Documents/Competitions/Active/SmartCar_USTB
cd ~/Documents/Competitions/Active/SmartCar_USTB
open presentation/index.html
```

If the branch already exists locally, use `git fetch origin` followed by `git switch codex/interview-presentation` and `git pull --ff-only`.
