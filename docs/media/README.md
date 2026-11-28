# Media checklist

Screenshots and the demo video for the main README. Save them in this folder with these exact names, then uncomment the matching block in the main `README.md`.

| File | What to capture | Tips |
|---|---|---|
| `reader-typing.jpg` | The X4 Pro showing a few lines of typed text | Use daylight or the front light, shoot straight on, and keep the reader filling most of the frame. About 1200px wide is enough. |
| `typing-page.png` | The browser typing page with some text in it | `Cmd+Shift+4`, then press Space and click the browser window. |
| `reader-tmux.jpg` | The reader mirroring a terminal, for example with `htop` or a shell prompt | Optional. |
| `wifi-setup.jpg` | The reader's "WiFi setup / Join this network" screen | Optional. Helps first-time users. |

## Demo video

The best demo is a single 10–20 second shot: type on the laptop with the reader next to it, so you can watch the words appear on the e-ink screen.

Don't commit the video to the repo, because big files bloat every clone. Upload it through GitHub instead:

1. Open `README.md` on github.com and click the pencil to edit.
2. Drag the `.mp4` (under 10 MB) into the editor where the `MEDIA` comment is.
3. GitHub uploads it and inserts a link that plays inline. Delete the comment and commit.

To shrink a video first:

```sh
ffmpeg -i demo.mov -vf "scale=1280:-2" -c:v libx264 -crf 28 -preset veryfast -an demo.mp4
```
