# Driving test mode

A driving test is a short series of lessons ("parts") that a trainee drives one after the other under test conditions. The simulator grades it **PASS** or **FAIL** by itself, from the saved sessions, against written criteria. The instructor (the examiner) starts the test and can abandon it, but cannot set or change the result.

> **The pass criteria shipped in `data/tests/` are placeholders.** They have not been confirmed by the Nigerian Army. Every test file says so in `criteria_status`, the instructor screen marks them, and the result sheet prints the warning. Replace the figures (see [Changing the criteria](#changing-the-criteria)) once the school confirms them, then remove the word PLACEHOLDER from `criteria_status`.

## What happens during a test

1. On the **LIVE** tab, assign the trainee to the station as usual. The **DRIVING TEST** box on the right shows the tests (use `<` and `>` to pick one) and whether this trainee may take it now. Press **Start test**.
2. The station is put under **test conditions** and part 1 is loaded. Under test conditions the trainee's screen shows *DRIVING TEST* instead of the score and does not list faults as they happen; the examiner still sees everything.
3. When a part ends, the session is saved as usual (automatic saving, or **Save to records**). The saved session is added to the test, the test is re-graded and the next part is loaded straight away.
4. As soon as the result is certain, the test ends: **PASS** after the last part, or **FAIL** as soon as a limit is broken (a critical error, a part below its score, too many faults). The station leaves test conditions and the instructor screen shows the result.
5. Print the **result sheet** from the trainee's dashboard on the **REPORTS** tab (**Result PDF**) or with `ids_records test-result`.

![Instructor screen during a test](images/test_instructor.png)

![Trainee screen during a test: no score, no fault list](images/test_driver_view.png)

**Abandon** (type the reason in the box first) ends a test without a result, for example after a station or power fault. An abandoned attempt counts neither as a pass nor as a fail, and the trainee may start again at once. A test that can already only end in FAIL cannot be abandoned. Only the examiner who started the test, or a chief instructor, may abandon it.

If the examiner loads a different lesson in the middle of a test, that run is saved as ordinary practice and the test waits for its next part. **Load part N** reloads the next part (and puts the station back under test conditions).

## How the result is worked out

Each scored event in a part is put in one class:

| Class | Which events |
|---|---|
| critical | events the lesson marks critical: collisions, running a red light, the instructor's **Critical (fail)** button and so on |
| serious | events that cost at least `serious_penalty` points (placeholder 15: for example a rollback on the hill or a collision that the lesson does not mark critical) |
| minor | every other event that cost points (a stall, a short lane departure, a little over the limit) |

The test is passed only if **all** of these hold:

* every part was completed (not stopped by the time limit or the e-stop) and is the right lesson;
* every part reached its minimum score: the part's `min_score`, else the test's `min_part_score`, else the lesson's own pass mark;
* critical errors over the whole test are at most `max_critical_errors` (placeholder 0);
* serious faults over the whole test are at most `max_serious_faults` (placeholder 0);
* minor faults over the whole test are at most `max_minor_faults` (placeholder 15);
* if set, the average score of the parts is at least `min_average_score`.

Fault totals only go up, so with `stop_on_fail` (placeholder on) the test ends at the first part that makes a pass impossible. The grade depends only on the saved sessions, so anyone can re-grade an attempt from the records (`ids_records test-result`) and get the same answer. The result is frozen in the attempt record when the test ends; if the test definition is changed later, the result sheet notes any difference.

![Result sheet](images/test_result_sheet.png)

## Who may take a test

`ids_records tests NA/12345` and the instructor screen say why a test is not open yet. A trainee may start a test when:

* every required lesson of the test's syllabus `level` is complete (each pass approved by a chief instructor, as the syllabus asks), or that level was credited on entry. The level does not have to be signed off yet;
* no other attempt at the same test is in progress, and the trainee has not passed it already;
* after a FAIL, `retest_wait_days` have gone by (placeholder 7);
* `max_attempts`, if set, is not used up (abandoned attempts do not count).

Sessions driven as part of a test are graded by the test only. They do not count as lesson passes for the syllabus and are not put in the chief instructor's sign-off queue.

With `"required_for_signoff": true` a chief instructor cannot sign the level off until the trainee has passed the test. Both shipped tests leave this off until the Army decides whether the test is part of level progression.

## Shipped tests

| Test | After level | Parts | Notes |
|---|---|---|---|
| `nasst_basic_test` Basic driving test | basic | move off and stop, 12 % hill start, reverse park | each part at its lesson's pass mark (70) |
| `nasst_road_test` Road driving test (Kaduna) | intermediate | Ali Akilu Road route, Unguwar Sarki route with traffic | 75 per part, 70 for the traffic route, as the syllabus asks for these lessons |

## Test files

`data/tests/<id>.json` (format `ids-test-1`):

```json
{
  "format": "ids-test-1",
  "id": "nasst_basic_test",
  "title": "Basic driving test",
  "syllabus": "nasst_driver",
  "level": "basic",
  "required_for_signoff": false,
  "criteria_status": "PLACEHOLDER: ...",
  "criteria": {
    "min_part_score": -1,
    "min_average_score": -1,
    "max_critical_errors": 0,
    "max_serious_faults": 0,
    "max_minor_faults": 15,
    "serious_penalty": 15,
    "stop_on_fail": true,
    "retest_wait_days": 7,
    "max_attempts": 0
  },
  "parts": [
    { "lesson": "basic_moveoff_stop" },
    { "lesson": "basic_hill_start", "min_score": 75, "title": "Hill start" },
    "basic_reverse_park"
  ]
}
```

`-1` means "not used" for the two score fields, and `0` means "no limit" for `max_attempts`. `level` may be left out for a test anyone may take. Any lesson in `data/lessons` can be a part, including route lessons made in the Road Studio.

### Changing the criteria

Edit the figures under `criteria` (or a part's `min_score`) with any text editor, on the instructor PCs and on the records server PC, and restart the programs. Attempts that have already ended keep the result they were given.

## Records and commands

Each attempt is a file `records/tests/<attempt id>.json` with the examiner, station, start and end times, the session of each part and the frozen result. Every start, part, result and abandon is in the audit log. Attempts are shared through the records server like sessions.

```bash
ids_records tests                                   # the tests and their parts
ids_records tests NA/12345                          # may this trainee take each test now? past attempts
ids_records --user musa test-start NA/12345 nasst_basic_test --station "Station 1"
ids_records --user musa import REPORT.json --trainee NA/12345 --test ATTEMPT_ID   # add a part run without the instructor screen
ids_records --user musa test-part ATTEMPT_ID SESSION_ID                          # or add an already saved session
ids_records --user musa test-abandon ATTEMPT_ID --reason "station power failure"
ids_records test-result ATTEMPT_ID --pdf result.pdf
ids_records export-tests tests.csv [--trainee NA/12345]
```

Trainee dashboards list the trainee's attempts and flag a failed test that has not been passed since. Course reports (screen, PDF and text) count candidates, attempts, passes, fails, abandoned attempts, first-time passes and the pass rate for each test.

## Station command

`exam <text>` puts a station (or `@N exam <text>` a shared-session slot) under test conditions and shows the text to the trainee; `exam -` ends them. Like `trainee`, it never changes the simulation, stays in force when a new lesson is loaded and is reported by `info` as `exam`. Joined driver stations get it in bit 25 of the `IDSB` vehicle packet flags ([INTERFACES.md](INTERFACES.md)).

## Open questions for the Nigerian Army

* The real pass criteria: fault classes and limits, part minimum scores, retest wait and attempt limit.
* Whether a test must be passed before a level can be signed off (`required_for_signoff`).
* Whether examiners must be chief instructors, or must not have taught the candidate.
* Which lessons make up each test, and whether there should be tests for the heavy-vehicle and armoured courses.
