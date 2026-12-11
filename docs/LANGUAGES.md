# Screen languages: English, Hausa, Yoruba and Igbo

The driver station (`ids_viewer`) can show its on-screen text in **English**, **Hausa**, **Yoruba** or
**Igbo**. The language changes only what the trainee reads: the simulation, the scoring, the
recordings, the reports and the instructor station are the same in every language, and the
instructor still sees the session log in English.

![Driver station in Yoruba](images/viewer_yoruba.png)

## Draft translations: native review needed

The Hausa, Yoruba and Igbo text was written **without a native speaker**. It is a draft. Each
language file says so (`"review_status": "machine_translation_needs_native_review"`), and the
driver station shows a small orange note in the corner ("Fassarar na'ura ce ...", "Ìtumọ̀ ẹ̀rọ ni
...", "Ntụgharị igwe ...") until the file is marked as reviewed.

Before trainees use these languages, ask a native speaker who knows driving and military terms to
read every line of `data/lang/ha.json`, `yo.json` and `ig.json`, correct it, and then change
`review_status` to `"reviewed"`. That removes the note. Words that need particular care:

* control names on the dashboard lamps (`hud.*`), which have to be short and clear at a glance;
* the scoring phrases (`phrases`), which tell the trainee what they did wrong;
* Yoruba tone marks and Igbo dotted vowels, which the files use throughout.

## Choosing the language

In order, the first of these that is set wins:

1. `ids_viewer --lang ha` (`en`, `ha`, `yo` or `ig`), for one start;
2. the `IDS_LANG` environment variable, for one PC or one shortcut;
3. the file `data/lang/station.txt` holding just the code (e.g. `yo`), for a station's default;
4. English.

While driving, **F12** steps through the languages found in `data/lang`, and shows which one is now
on. The instructor station shows each station's screen language on the line under the lesson.

## What is translated

* Dashboard lamps, the speed, rpm, gear and input line, air pressure, payload and road surface.
* The lesson panel: status, PASSED / NOT PASSED, the driving-test lines and the connection warning.
* The help panel (F1), the night-vision warning, the VR cab panel and the licence warning.
* Lesson messages on the trainee's screen: each English phrase listed under `phrases` in the
  language file is replaced (whole words only, longest first), for example
  `SCORE stall: engine stalled (-10.0)` becomes `MAKI mutuwar inji: inji ya mutu (-10.0)` in Hausa.
  A phrase that is not in the table stays in English, so new lesson rules show in English until
  someone adds them. Lesson titles and vehicle names stay as written in the lesson and vehicle files.

Not translated (yet): the instructor station, Road Studio and the command-line tools, which are
used by instructors and administrators.

## Fonts

English keeps raylib's built-in font, exactly as before. The built-in font has no ɓ ɗ ƙ ƴ, ẹ ọ ṣ,
ị ụ ṅ or tone marks, so the other languages draw with **DejaVu Sans** (`data/fonts/DejaVuSans.ttf`,
free licence in `data/fonts/DejaVuSans-LICENCE.txt`), loaded with exactly the characters the
language file uses. Tone marks written as separate combining characters (for example ẹ̀ = ẹ +
U+0300) are placed over the letter before them. If the font file is missing the station falls back
to English and says so in its console output.

## Adding or changing a language

A language file is JSON:

```json
{
  "code": "ha", "name": "Hausa", "native_name": "Hausa",
  "review_status": "machine_translation_needs_native_review",
  "strings": { "hud.handbrake": "BIRKIN HANNU", "hud.air": "iska {0} bar", "...": "..." },
  "phrases": { "engine stalled": "inji ya mutu", "stall": "mutuwar inji", "...": "..." }
}
```

* `strings` holds every key of `data/lang/en.json`. `{0}`, `{1}` ... are filled in by the program
  (numbers, names) and must stay in the translation. A missing key shows the English text.
* `phrases` maps English text from lesson messages to the translation. Rule names from the lessons
  (`stall`, `keep_right`, `posted_speed_limits` ...) can be listed too.
* Save as UTF-8. Any language written in the Latin script works the same way; put the new file in
  `data/lang/` and it appears under F12 and `--lang`.

`ids_deploy_tests` checks that every language has every key, the same placeholders as English, and
a glyph for every character it uses.
