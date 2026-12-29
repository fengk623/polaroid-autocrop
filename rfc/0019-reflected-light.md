# RFC-0019 — Where a photo comes from, and reducing reflected light

Status: Accepted (U067) · PRD F03, F05

## Source of a file
The user can say where a file comes from: a **scan**, a **copy shot** (a print photographed square on, on a stand) or a
**phone photo** (hand-held). Not chosen is the default. It is stored on the scan (`captureSource`,
docs/project-format.md) and never guessed.

| Source | Detection | Perspective | Reflected light |
|---|---|---|---|
| not chosen | as before | follows the setting "Correct perspective automatically" | — |
| scan | as before | never automatic | — |
| copy shot | as before | never automatic | switch |
| phone photo | with `DetectParams::perspective` | tried at once; switch | switch |

Choosing scan or copy shot does not detect again, so their results stay exactly as they are. Choosing phone photo detects
again at once, and so does changing a phone photo back; boundaries set by hand are kept. Prints that are not found again
are asked about, as with "Detect again", when they carry anything of the user's (ratings, edits, exports, a review mark,
…) or when nothing is found (Cancel there takes the new source back); prints that were only detected make way without a question. The perspective switch of a phone photo only turns the correction of its prints
on and off (one undo step); its prints are looked for at any angle either way.

A new source, Reduce glare and the perspective switch are one undo step each, for all files they were set for (#171).
Correct Perspective and Detect Again on a file are one undo step too, there from the moment they are asked for: Undo while
they run cancels them (#176). Detect Again and Correct Perspective take every selected scan, together one step (#185). A scan that such a run leaves as it was keeps the step while another scan of the run has changed, so that Undo there takes back the whole run (#187). A run that changes nothing leaves no step;
an Undo that comes within a second after its end was meant for it and takes nothing back, with a message.
The step of a source that detects again keeps the file's prints with their own undo history and detected boundaries:
Undo puts them back and stops a detection that is still running or asking, Redo brings the new ones again. What is no
undo step of a print (ratings, labels, exports, relinks) stays as it is now on the prints that both have.
A scan's steps and its prints' steps are one history: a new step gives up everything that was taken back before it.

## Reflected light
A glossy print photographed under a lamp or a window reflects light into the camera. The reflection adds to the picture
in linear light: `seen = picture + light`. `GlareMap` (`fk/glare.hpp`) estimates `light` for one picture area, assuming
that it changes slowly from place to place and is neutral in colour.

1. The picture is sampled at 64 × 64 cells of 6 × 6 points, laid out in the picture's own perspective, so the estimate
   does not depend on the resolution of a preview. The darkest colour channel in linear light is kept.
2. Each cell has a dark (8 %) and a bright (92 %) value; around each cell the darkest and brightest places count. An
   even area (a sky) has no dark detail that could show a reflection, so its weight is near zero and it takes the light
   of its surroundings.
3. The picture's own black level is that of the darker 70 % of the weighted places (a third at first; #157: skies and
   white objects were darkened). What lies above it is reflected light,
   smoothed over 7 % of the picture and never more than the darkest detail there.
4. `picture = seen − light` in linear light, for every colour channel, inside the picture area only. The print's frame
   keeps its pixels, and so does the alpha channel.

### Marked by the user
A light sky, a white wall and a weak reflection leave the same traces in one picture, so step 3 has to be careful and
weakens real reflections little. In the Edit panel the user can mark where they are (Mark reflections: a drag adds an
ellipse, a click removes the one under it; `ScanRecord::glareMarks`, one undo step each). With any mark on the file only
the marked places change, in every print:

1. The picture's own black level is that of the darker 25 % of the weighted places right around the mark (up to 1.7 of
   its radii). What lies above it inside the mark is reflected light. Small marks are looked at cell by cell, large ones
   over up to 5 x 5 cells.
2. It is smoothed over 0.4 of the mark's mean radius, inside the mark only, and fades out towards the edge as
   `min(1, 1.15 (1 − r²))`. Marks that overlap do not add up.
3. It is never more than the highest smooth bump `h (1 − r²)^p` (p = 1.5, 3 or 6) that fits under what is lifted: 10 %
   of the weighted places may lie below it, and it gets 1.2 of that height. The dark parts a light subject has of its
   own keep the bump low, so a generous mark on a light subject takes little of the subject's light (#157).
4. A mark on another print changes nothing.
5. The strength (`GlareMarks::strength`, a slider from 0 to 100 % shown when there are marks, `fkcli --glare-strength`)
   is the share of this light that is taken away, all of it by default. A mark over the whole picture has nothing around
   it to compare with and does nothing. For one build the upper half of the slider also took away what does not look like
   a reflection: on real photos bright streaks stayed, and marks on a sky or a wall became dark blots (#157).

Measured with reflections of four sizes and strengths added to 31 real pictures, the mark 15 % off centre: marks
of 1.5 times the reflection's size take away 31–38 % of the difference (looking for it: 0–22 %), and 97–100 % of the
pictures get closer to the clean one; at 2 times 29–42 % (84–100 %), at 3 times 4–38 % (65–97 %). A mark of 0.15 or 0.3
of the picture's sides where there is no reflection darkens the marked place by 1.2 or 1.5 levels of 255 (3.0 and 5.2
without step 3).

The scan file is never written. `ExportRequest::reduceGlareIn` switches it on for one export; the plan then says
"reflected light reduced", and the export counts as not bit-exact. When no reflected light is found (< 1 % of white, at marked places < 0.1 %) the
pixels are copied unchanged and the report says "no reflected light found", or "no reflected light at the marked
places"; the app tells the latter after the export.

Limits: what is burnt out in the photo stays white, and a bright streak is at most dulled: removing it would mean making
up the picture under it; a picture that really is hazier in one part looks the same as one
with a weak reflection, so the switch is off by default and per file.

Tests: `Export.ReducesReflectedLightInsideThePictureOnly` (found and marked),
`Export.AMarkOnALightSubjectKeepsItsOwnLight`, `Project.CaptureSourceRoundTripsAndIsAbsentByDefault`, self-test
"source".
