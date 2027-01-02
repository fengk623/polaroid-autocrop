# RFC-0004 — Detection

Status: Accepted · Module: `core/detection` · PRD F02, F03, F09 · Tests: `tests/core/test_detection.cpp`, CTest `eval_corpus` (`fkcli eval`)

## Stage A — proxy (memory O(proxy))
1. Proxy: exact box filter while streaming rows; factor `s = ceil(longSide / target)` (target 3000);
   float RGB in [0,1] of the encoded values (grey replicated).
2. Background model: median of a 2 % border band, then a 2nd-order polynomial surface (L, a, b) fitted to
   background-classified pixels (two iterations) absorbs uneven lighting; σ_bg = MAD of ΔE on background. ΔE up to
   max(3σ + 3, 6) counts as background; when σ comes out above 0.9, the fit is repeated with 6 at most, and kept when
   that shows a calm ground (σ < 1 and < 0.75 of the first): a JPEG's coarse colours otherwise let pale frames on
   white (ΔE 7 to 9) into the model (#138). Grounds with a real texture stay above 1.1 there. The narrow fit must
   also be the whole ground: at most 5 % of the scan's border may lie outside it. A sheet under the prints that ends
   inside the scan is a second level of the ground, not an object. Prints that the scan cuts off lie along the
   border as well: when the wide fit then gives no print, one below 0.6 or the whole file as one, the narrow one is tried and kept when its
   summed confidence is at least 0.5 higher (#177). When the narrow fit was taken and a print is below
   0.6, or more than 15 % of the stretches of 16 border pixels lie more than ΔE 2 beside it on average (a faint step,
   or a JPEG of quality 30), the search runs once more with the wide fit, whose result counts when its summed
   confidence is at least 0.5 higher, or not lower with fewer prints below 0.6 (#170).
   The Lab image, both fits and the verdict on the whole ground do not depend on which of these readings is made:
   they are made once a proxy and shared by all its readings, the search at any angle and the checks after them
   (U100).
3. Distance: CIE76 ΔE in approximate Lab (sRGB assumption only for detection) to the local background.
4. Hysteresis mask. Strong: ΔE > max(6σ_bg + 3, min(Otsu, 20)), opened (≈ 0.3 mm). Weak:
   ΔE > max(3.5σ_bg + 1.5, 2.5), closed (≈ 0.6 mm) then opened with ≈ 1 mm (frames are ≥ 4 mm wide; dust and
   scratches are thin). Weak components that touch a strong component are kept (a dark frame next to a
   visible picture); then close and fill holes.
5. Connected components (8-connected); keep area ≥ 60 % of the smallest image area at the scan's DPI.
6. Per component: convex hull → minimum-area rectangle (rotating calipers), without what sticks out of a side that is straight
   otherwise (U154, `rectWithoutBumps`): at most a quarter of its length, further out than 0.8 % of the shorter side (at least
   2 px), not both of its corners, and only of a component that fills 93 % of the rectangle. Not of one that reaches the scan's border with
   a side of its print within 4 mm of it: `trimBorderBand` takes that strip off.
7. Card test: a component is one card when its size matches a film type within
   min(type tolerance, 2.5 mm) + 1 % of the long side (DPI known; 4 mm + 3 % when the DPI is estimated).
   The outline may include ≈ 1 mm of scanner shadow; stage B removes it.
   a. **Band along the scan border** (since 1.0.0-rc.2, U055, W-11): a candidate cut by the scan border may
      have absorbed a soft shade between the print and the border (weak foreground joined to the paper); stage
      B looks only ≈ 2 mm inside the outline and would never reach the paper. For each side whose central 60 %
      lies on the border (≥ 25 % of it within 2 px or beyond), the line-averaged colour inward (in-scan samples
      only) is compared with the frame colour of the other sides (mean of their 1–3 mm bands, which must agree
      within ΔE 6). When the side starts with a band of another colour (ΔE > 4 for 0.5 mm) and the frame colour
      begins within 6 mm (ΔE below max(2.5, half the band's) for 1 mm), the side moves in to 0.5 mm short of
      that point, provided the rectangle still is a card. A side whose band is frame coloured (paper continuing
      past the border) is left alone. Not for split, single-print or frame-not-visible candidates.
8. Not a card →
   a. **Touching prints**: `splitByHull` cuts the component's boundary points with a straight line (tilted up to
      ±6° against the merged rectangle, every 1° and L/160) so that both parts are card sized; points within
      ±0.8 mm of the cut are the shared seam and are ignored when sizing the parts, whose seam side is then
      moved onto the cut. Cuts where both parts fit are preferred; otherwise one part must fit and the other is
      split recursively (≤ 4 prints). Fallback: equal division. Parts get `touching_split`.
   b. **Faint frame** (component smaller than a card): line-averaged outward profiles (central 60 % of each
      side, 1 px steps, 3-tap smoothing) find the frame→background transition at half the contrast between
      the level right outside the component and this profile's background level. Accepted only when the
      component has the size of a film type's image area and every growth matches that type's border for one
      orientation (±max(1.5 mm, 30 %)), and the grown rectangle is a card → `low_frame_contrast`
      (confidence ≤ 0.55, always reviewed).
   c. Otherwise **frame not visible**: grow every side by max(found growth, largest border of any film type)
      so that the real card is certainly contained → `frame_not_visible` (confidence ≤ 0.3).
      In the result a side of that box with an end outside the scan becomes the scan's border (#183).
9. **Effective resolution**: scanner software may scale the output (measured: 103 %) and keep the nominal
   DPI tag. Components with a card's aspect ratio (±2 %) and size (±6 %) give the median scale k; when
   |k − 1| ≥ 1.5 % the DPI used for detection becomes DPI·k (`dpi_rescaled` warning). Not applied when the DPI
   is unknown.
10. **Single-print scans** (cropped to one print in the scanner software): when no candidate is a card and the
   scan itself is card sized (−8 … +12 mm), the whole scan is the print (`print_fills_scan`). Thin background
   slivers along the border (colour differs from the frame band 3–4 mm inside, ending within 3 mm) are
   trimmed — unless the sliver has the colour of another side's frame band (ΔE < 6): then it is the frame of a
   print with thin borders whose band 3–4 mm inside is already the picture (BUG-MAC-1: a cropped Instax Mini
   lost its 3 mm side and bottom frame from the outer). Sides on the scan border are locked (not refined, not counted in refinement statistics) and the
   outer is clamped to the scan; confidence ≤ 0.8 (check recommended), since the frame may continue beyond
   the scan.
   **An added margin** (#131, U125, `even_margin.cpp`): when at most one print was found, and it is the whole file or not sure, the file's
   border is checked for a margin of one even colour (tenths of a side, averaged row by row, within 0.7 levels all around). Its end on
   each side is the steepest step of at least 0.6 levels that lies straight across the side, up to 19 px beyond the last even row (a
   JPEG's blocks carry a trace of the paper that far). A side whose step is below 1.5 levels has the width of the others when these agree; one
   side wider than three equal ones is tried as found, then as wide as these. The part inside is read as a file of its own and taken when it is
   one print of a known type that fills it (0.7 or more) with paper on all sides of its picture. Its outline is then a measured one.
   Since U130 the margin may be on some sides only: the sides whose outermost rows are even are put together by colour (0.7 levels),
   and each colour is tried as the margin of its sides, the one of the most sides first, up to 0.4 of the file deep. Even paper up to the
   border (a print drawn by an app) is such a colour too; what is inside it is a picture without paper and is not taken. The other sides
   differ from the margin by 3 levels or more, and every step is a clear one (1.5 levels), because real paper has small steps of its own. From 6 levels on, the step also has to
   run along the side within 1.5 px: the ground around a print that lies a little turned does not.
   When all four sides are even but not of one colour (a scanner's lid), they are tried together first. More than one
   thing found is no obstacle when none is sure. The outline's shape is measured then: more than 2 % off its type's and within 1 % of
   another type's, the type is in doubt (0.70).
   Since U131 one print that is already sure is compared with the margin, too. When its corners are more than 1 % away from the margin's
   ends, the part inside is read, if these ends are plain steps (6 levels) and straight, or if the outline is upright. That reading is taken at 0.8 or more; at 0.7 only
   when the outline is more than 4 % off its type's proportions (a photo of a turned print, with a margin around the photo, is right already).
   Since U134 a margin whose pixels all have exactly one value (60 of 61 in a row, two rows or more; not 255 or 0) is taken for added whatever the
   paper's colour is: none of 18 154 files without such a margin has one. The paper begins at the greatest step of the pixels' mean distance from that value, within
   18 px of the last such row (a JPEG's blocks). The other sides count when their outermost rows show less than a third of the paper's distance. That part is tried
   first; not for a sure print that lies turned. Since U139 the paper begins at the first step that is half of the greatest one, or 7 levels in two rows, after the last row that has the
   margin's value again (paper with a pale rim). Rows more than 15 levels off the margin in the middle and four times as far as at the paper's corners are the picture's: they and the 10 px before them do
   not count, which gives a second answer where it matters (a dark card looks alike). A side without a row of one value has a margin only when one of its first 12 rows is within half a level of the margin
   and the outermost two within two, or when the margin is as wide as on another side. A whole file whose inside gives no print keeps its type and picture and gets the margin's ends as
   its outline, at 0.70, when these have its type's proportions within 3 %. When it gives no print, a print that is the whole file gets 0.70 at most (`low_frame_contrast`). Beside a sure print, things below 0.3 are no obstacle.
   Since U145 a sure outline that reaches, at the middle of a side (U150), more than 1 % of the file out into a margin measured on all four sides counts as wrong: the inside is read, and taken at 0.7 or more; when it gives no print, the outline
   gets 0.70 at most (`film_type_uncertain`). A margin whose ends are the outline's own corners confirms it. This is asked of upright and of nearly level outlines (2 %).
   Since U146 the inside is read for each possible margin until one reading is sure; else the surest is taken. A side without a row of the margin's value that only has the width of another side is margin only when
   its rows are nearer to that value (0.6 times at most) than the four rows behind them.
   Since U148, when the whole file is an unsure print (below 0.7) and is more than 2 % off its type's proportions, an unsure reading of the inside (0.3 or more) with its own type's proportions takes its place, when (U151) the margins of all sides together are at least 10 % of the longer side.
   A side of the margin that is not seen, or seen further in, may also be as wide as the side across from it (a margin of 5 % is wider at the top and the bottom than at the left and right), when the three others
   end within 48 levels of the margin; a dark picture's edge is further off.
   Since U140 a file with an unsure print (below 0.6) over more than 80 % of it is searched for a gap: rows or columns of one colour (92 % within 14 levels) from side to side, 1 % wide or
   more, between two sides of which neither is of one colour (less than 80 %). That is a scan of several prints, cropped between them, and the print is left out (`hasAGapAcross`, #144).
   Since U141 the merge of both searches (perspective correction on) ends with one more look: when all that is left covers less than 4 % of the file and nothing reaches 0.8, a file that the search
   for upright cards took for one print is that print again, and otherwise the small things get 0.45 at most (`doubtWhatIsLeftAlone`, #167).
   Since U142 a whole-file print that is unsure (no picture found, or below 0.8 with a doubted type) and whose resolution is not from the tag needs paper at the file's sides: on at least two sides, 57 % of the
   strip from 0.6 to 3 % of the shorter side lies within 8 levels of its median (`hasPaperAtItsSides`, #144). Otherwise it is a photo of a table and leaves; with the option off the search at any angle is asked,
   for the notice `prints_at_an_angle`.
   Since U147 the paper is also looked for further in (70 % within 8 levels from 2.0 to 4.4 % of the shorter side): a thin margin that was added, or a sliver of the ground, may lie before it.
   Since U143, with the option on, such a photo leaves before both searches are merged when the search at any angle found a print of 0.5 or more in it. And of exactly two sure prints the smaller gets 0.55 when no
   plane gives both the sizes of their types: more than 2.4 mm off on average over the eight corners (`offOnOneTable`, #144).
11. Film type and orientation: see Inner detection.

## Stage B — full-resolution refinement (memory O(band))
All profile lines of all prints are sampled in one increasing-row pass (`readRows`, 64-row bands). Outer
lines: ≤ 200 per side, perpendicular to the proxy edge, from `half = 4·s + 16` px outside to `half` + 2 mm
inside (the inner end must be real paper even when the proxy outline includes a scanner shadow).
**Outer crossing, paper side first (since 0.7.0-alpha.2, U012, UX-02).** Per line: paper = median of the inner
fifth, backing = median of the outer fifth. Walking from the paper end outward, the paper ends at the first of
(each persisting, on 3-px smoothed values):
- *toward the backing*: the colour projected on the paper→backing direction passes half way. On a backing
  lighter than the paper, where the print casts a soft shade rising to the lid, a quarter of the way — but only
  on such a ramp (quarter → three quarters wider than max(6 px, 0.2 mm), below 305 dpi 0.5 mm, at least 3 px: U154); on a sharp step the quarter point is
  still inside the blurred edge (a generated scan showed a 0.74 px cut), so half way. On a darker backing a
  rolled, darker paper edge ("shoulder") stays paper until half way.
- *darker than the paper on a lighter backing*: the luminance drops below the paper's by 0.3 of the
  backing–paper luminance difference (persist samples; two samples when the drop reaches 1.5× that) — the
  shadow band (≈ 0.5–2 mm, darker than paper and lid) and the dark edge line of a white print on a white lid.
  A colour shift without darkening (yellowed paper) stays paper.
- *of the backing's hue* (U116, #180): a shade can be as light as a pale paper, and then neither rule sees where it
  begins; the profile ends at its far side. A shade darkens and does not colour, so it keeps the backing's hue. The
  side's line is fitted first; for the points more than max(2 px, 0.15 mm) outside it, the paper ends where everything
  further out has a hue nearer to the backing's than to the paper's. Only where that moves the point by max(4 px, 0.3 mm)
  to 2.5 mm, the backing is lighter by 4 % or more, and the two hues are apart. The line is then fitted again.
- *cut by the border* (U118, #180): a side whose middle lies on or beyond the scan's border and of whose profiles fewer
  than half see an edge is not measured. It stays where the pass saw it. The few edges found there are the picture's or a
  shade's and would turn the side into the paper.
The previous rule crossed from the backing side and landed on the outer end of that band: on the owner's
826 dpi white-on-white scan 0.9–1.9 mm outside the paper. Lines whose inner end is not this side's paper
(colour ≠ the side's median paper by > max(0.25 C, 4σ)) are dropped — near the corners they run into the
neighbouring side's shadow. The contrast is judged against the backing's noise.
**Profiles cut off by the scan border** (tightly cropped single-print scans): their backing is the most distant
in-scan samples and their threshold uses the print's contrast from complete profiles; when the paper reaches
the border, the border position is a containment point (not a fit point) — the paper continues outside the scan.
Such a profile's inner end may lie in the picture instead of on the paper (a thin margin; a file of about
100 dpi, where a profile reaches 5 mm out and 7 mm in), and then it reads "paper up to the border" where
the paper ended before it. A border position further out than the outlier gate below is therefore no
containment point when at most a quarter of the side's crossings are such positions (#131), or when the
pass saw the side inside the scan there (its outline more than 1.5 mm from the border) and the fitted line
lies within 1.5 mm of that outline (U102, #180): the pass saw ground beyond the side and the other
profiles measured the side where the pass saw it, so the paper ends there. A side that the border cuts,
or a print that fills the scan, is no such side: the pass saw it at the border.
Robust line fit (LMedS-initialised Tukey IRLS) on the lines outside the corner zones; the line is translated
outward until every accepted crossing is inside — **containment by construction** — plus the safety margin
(default 1 px). Not counted for the translation: crossings further out of profiles that begin at the line itself (the line lies in the
innermost fifth, which stands for the paper, and at most 3 mm inside the start), where most of the side agrees on the line (U154); isolated single-line outliers beyond 4σ + 2 px, and outliers
beyond that gate inside the corner zones (the corner is contained by the two side lines; profiles there cross
the neighbour side's shadow or the rounded corner). Corners = intersections.
**The dark line along the paper (U156)**: a thin dark line lies between the paper and a lid lighter than it. Where it is faint a profile
misses it and goes on to the shade, 0.3 to 0.8 mm further out. Each point is asked for a dark line just inside it (`endAtTheDarkLine`:
darker than the paper inside it by 1.5 and by 3 σ of that paper; the samples behind it rise like a shade instead of keeping the paper's
lightness, which a pencil line on the paper does; the end is half way down into the line and at most max(1 px, 0.08 mm) inside it).
Where at least 60 % of the points then agree on a line further in, and more than before (or 80 %), that is the side's line. Points
still 0.15 mm (at least 2 px) outside it are asked again near the line, if σ is at most max(1.5 px, 0.09 mm). Then the containment.
**A second look inside a wide shade (U155)**: a shade up to 3 mm wide counts as a part of the print in the pass, and the profiles of
that side begin so far out that their inner end hardly reaches the paper. Where a tenth of a side's profiles find their edge more than
1 mm inside the side the pass saw, and the points spread by more than 0.15 mm (σ) or moved the line out by more than 0.3 mm, the side is
measured once more, with profiles from 2 mm inside the innermost sixth of its points to 3.5 mm outside it. The result counts only if at
least 80 % of the profiles see an edge, σ is no larger than before and the line turned by less than 3°. Not done where the profiles of
the first look already reach more than 1.5 mm out (files of low resolution).
**Single-print scans**: a side whose line passes its own scan border (the paper leaves the scan there) becomes
that border; clamping its corners instead turned the side and cut paper between them (owner's img001: 3–5 px).
**Locked sides**: a side whose probes 1.5 mm outside are foreground in the stage-A mask (> 30 %) abuts a
neighbour; it keeps the proxy estimate plus the safety margin (no background to measure against),
`touching_neighbour`, confidence ≤ 0.55.
Inner quad edges: same sampling, frame→image crossing, robust fit; a fit that moves more than 0.9·half from the
proxy estimate is rejected. Round frames: 180 radial rays, robust circle fit.

## Inner detection (proxy)
Per side of the print rectangle: frame colour F and spread τ from a band 1–3 mm inside the edge; for each
depth, the fraction of non-frame pixels and the line-averaged gradient |ΔE(d+1) − ΔE(d−1)| over the central
60 % of the side. For every film type × 4 orientations within size tolerance, the predicted border per side
selects the strongest real edge (peak/texture ≥ 2.5; ≥ 4 = strong) within ±max(3 mm, 50 % of the border),
weighted by a Gaussian of the distance to the prediction; texture peaks are used only when no real edge
exists. Where a side has no edge in that window, one on the next pixel of the proxy counts too, if the resolution
is a guess (no trusted tag) and two things or more are judged by it (#180, U106): a 1000 px copy of a scan has 0.24 mm
a pixel, and the picture's edge of a real Polaroid 600 at the border lay 0.05 mm beyond the 3 mm. The guess that was
right then had a print without a picture, and one 24 % off, where an Instax Square's margins fit, ended the search.
Not at a trusted tag, where the millimetres are known (with a tag 20 % off, wrong types went from 0.70 to 1.00), and
not for one print alone, which refutes no wrong guess (an Instax Square cut at the top became a Polaroid 600).
A real edge with picture already outside it (the lines 0.3–1 mm outside are mostly non-frame) lies
inside the picture and is used only when no real edge in the window has frame outside it (since 1.0.0-rc.2,
U055, W-11: a light strip along the frame, then a dark picture — the strip→dark edge is stronger than the
frame→strip edge and lay nearer the prediction). Real Polaroid 600 prints measured 5.6 / 6.8 / 7.9 / ≈21 mm borders (left/right/top/bottom) against
the nominal 4.5 / 4.5 / 6 / 22 mm, so the window must be wide. Score = size error + per-side distance to prediction +
picture inside the predicted border (0.5 × the depth, in mm, of lines that are mostly non-frame between the edge
and 1 mm before the chosen inner edge, ≤ 6; since 1.0.0-rc.2, BUG-MAC-1: on a thick-border-at-the-bottom
Instax Mini the half-turned orientation found texture and label edges near its predictions and won) +
corner evidence (round frames: the image-square corners are frame coloured). Best (type, orientation) wins;
but where a round type wins and the middle of the picture is frame coloured too (a dark picture in a black frame,
#136), the corners say nothing: a rectangular type whose card fits better by 0.5 mm wins, and among types of the
same card the one whose picture area separates the mean colours inside and outside it best (squared ΔE weighted
with both areas; a rectangle needs 1.15 times the circle's value and at least 0.05, and its picture area gets 0.45). Then
the inner quad uses found edges, the prior elsewhere (`inner_prior_fallback`). Left/right asymmetry
> max(1.5 mm, 35 %) → `inner_asymmetric`. Round frames: radial refinement on the proxy, circle prior otherwise
(`inner_circle_prior`). Orientation = the type's upright border layout (widest border at the bottom).

## Photos of prints at any angle (`DetectParams::perspective`, off by default; since 1.0.0-rc.3)
Off = the results above, unchanged. On, after the passes above (`core/src/detection/perspective.cpp`):
1. **Outlines.** The proxy, averaged to about 1200 px, is cut at several levels of the distance from the
   background, of lightness and of whiteness (L* − 1.5 C*, paper on wood). A part whose hull is a quadrilateral
   that it fills (≥ 93 %) is a card outline; each side is the line most of the part's boundary lies on, so a lamp
   reflection or a finger does not bend it. What such a part encloses is a possible
   **picture area**, and so is what an even area of the photo runs around (white paper on a white table).
2. **Cards around pictures.** For each film type and turn whose picture proportions fit within 15 %, the card is
   projected around the picture; it counts when ≥ 70 % of every side inside the photo shows an edge and the
   margins are plain paper. This finds cards that touch, have a covered corner, or lie on a white table. The edge is
   looked for within 1.5 % of the print's size, within 3.6 % where the card runs out of the photo (#154): the
   margins of real cards differ, and a cut-off card has no outline of its own that would be found instead. A layout
   that fits without this goes first, and one found only this way gives 0.6 at most.
3. **Reading.** Sides are refined at full resolution (stage B), outlines of similar size together and at most
   3 mm to each side, so that small prints are not refined on their neighbours. A side lies along its edge
   points, plus the safety margin, not outside all of them as on a scan: shadows and paper that does not lie flat
   would push it out (#150). Bent paper has curved sides: where the first or last 30 % of a side's points lie on
   a line of their own clearly better than on the side's (at least twice, by 0.2 to 3 % of its length), the corner
   there is where these lines meet; not where some of the points still lie on the side's line (a
   pattern in the frame, #155). Only when that strays from the outline found is the containing one tried. The card is straightened with its homography and
   film type, turn and picture area are read there as on a scan (`detectInner`); quads and circles are mapped back
   exactly (a circle becomes the ellipse of its projected conic). The film type is the one whose margins are
   nearest to those around the picture found: the card's proportions alone (Polaroid 600 0.822, Instax Square
   0.837) depend on the focal length (#145). Without a resolution this is repeated for every print with the
   measured outline and picture: a layout that fits clearly better replaces the film type; one that fits
   better but not clearly, or two that fit almost equally well, give 0.7 at most and `film_type_uncertain`. The margins are compared with the published ones and,
   for Polaroid 600 and Instax Square, with those measured on real prints (`docs/film-types.md`), whichever are nearer.
   One set of margins comes from phone photos and is compared only here, not on scans (#145).
   Equally large prints of one photo (sides within 8 %; 15 % between an unsure print and sure ones, for cards seen
   at a steep angle, #145) with different types take the one that fits all of them best (a print counts at most 10 against a type, so one with a
   wrong outline does not rule the right type out, U128); a print that changes gives 0.7 at most and `film_type_uncertain`. Measured on 310 photos and scans searched at
   an angle: 28 changed, all to the right type (#167).
   **One table** (#145, U124, `table_plane.cpp`): prints on one table lie in one plane, so prints whose types agree with each
   other's sizes (0.6 or more, picture found; within 5 % when one measures the other, or sure prints of one type) give the size of every other one in
   millimetres. Two tilts, the focal length (a phone's unless the prints say otherwise) and one scale are fitted to the corners
   of these prints and of the one in question, as each card and as each picture in turn, lying either way. A size counts when the print's own corners are within 2.5 mm, all within
   3 mm, and the next size fits 1.8 times worse. Then: another card's size → read again as that type inside its outline, 0.7 at most with
   `film_type_uncertain` (0.8 when only the type was in doubt and the others are of different sizes); a picture's size → the outline is a
   picture whose white card was not seen on white: the card is placed around it the way up the others lie, if it is free there and the picture
   is found again, 0.55 with `low_frame_contrast`; no type's size, with three others → 0.55 with `size_implausible`. An Instax Wide has the size of a
   Polaroid 600 on its side: the type more of the others have. Not when the scale is known.
4. **Merging.** A print replaces what the passes above found in its place only when it is surer, or as sure with
   the same outline, up to 60 prints. Opposite sides 1° or more apart → reason `perspective`. Confidence ≤ 0.8; an outline known
   only from averages, or cut off with a side that shows an edge on less than 95 %, 0.6 (`low_frame_contrast`).
5. **What is not a print** (#141, #143). Dropped: an outline around two or more prints; the picture area of a
   print found straight on, or of a card placed around it; with a trusted resolution that fits a sure print, a card more than 10 % off its film
   type's size; a card more than 2.5 times smaller than two or more sure prints beside it (U105: an unsure one needed three), or, when unsure, 4 times smaller than a single sure one (#158); where three or more
   prints lie square to the camera, one at an angle below 0.5 that covers less than 0.3 of what they do (a straight
   scan with a print that was not found, #142). A ring that is not plain paper
   gives 0.45 at most. Without a trusted tag, a reading of 0.8 with nothing in doubt also replaces a surer one
   of another film type with the same outline.

A print is returned only when its picture is complete in the photo (Scott, 2026-12-25). When the card is not, it
gets `frame_cut_off`: the outline is where the film type puts it (0.55 when a whole side is outside) and the app
draws only the picture's box, and "full print" exports only the picture (`outlineEstimated`, until the outline is
edited). This holds for the prints of the passes above too: one whose outline and picture
reach the photo's border, or whose picture was only placed, not found, is left out (#144). So is a card marked
`frame_cut_off` by the search at an angle when a corner of its picture lies outside the photo by more than 1 % of
the card's size: that search goes by the picture's sides, which can cross outside (U107). So is a part of a card
that ends short of the border: beyond both corners of one end the margin goes on as the same paper (ΔE < 8, with
something else beside it, ΔE > 12) all the way to the border, so that end is a line across the picture. Half of a
Polaroid 600 has the size of an Instax Mini: in a photo without a known resolution, an unsure print (< 0.6) whose picture
was only placed is left out when a card of a sure print's type with a side in common would leave the photo there, and
when it is one half of a cut cluster and nothing touches it (the other half was left out). A print at an angle right
at the border that alone has another film type than two or more sure ones, all of one type, gives 0.45: it may be the
visible part of a card. A print not at an angle gives the same if all the sure ones are. A cut-off card
whose picture's margins do not fit its film type (`inner_asymmetric`) is left out (U105; it gave 0.45): its
picture's end is a line across the picture of a larger card that runs out of the photo, a pane of a window in
it for example. So is a thing of no film type in which the search at an angle found no picture either and
could only place one: the dark part of a cut card's picture where the paper cannot be told from the ground
(U105). Where neither search reads anything but that thing, it stays at 0.30, as with the option off. Cards of the search
at an angle that are all below 0.8 and together cover less than 4 % of a photo without a likely upright print are left
out when the upright search takes the whole file for one print, and get 0.45 at most otherwise: things in the picture
of a cropped print look like small prints in a wide photo (U137, #167). A print without its picture gives way to a
card at an angle when it is that card's picture, whatever its confidence. A print seen straight on whose sides are more than
10 % off its film type's proportions gives 0.45 with `film_type_uncertain`: a sheet of paper with text (#166).

**With the option off** (#183) the search at an angle is asked for one thing: in a file without a trusted resolution,
a thing of a film type below 0.6 whose picture was only placed, and that does not touch the scan's border, may be the
dark half of a card's picture. It is left out when its centre lies in the picture of a card that search sees straight
on (no `perspective`), with the picture found, at least 0.6, and it covers less than 85 % of that card. Such cards
then take the place of the unsure things they overlap, `frame_cut_off` included. A card at an angle changes nothing.
The search is asked for more since U126 (#115, #116). A thing of no film type and no print's size (`size_implausible`) counts as
such a part too: the picture of a white card on a pale cloth. When nothing at 0.5 or more was found, the whole cards seen straight on are
taken without any part to replace, unless one card (0.5 or more) is seen at an angle: such a photo needs the perspective correction. A print
below 0.8 whose type is in doubt becomes the card of the same outline (area within 5 %, centre within 2 %) that is sure of its type. Cards
whose proportions are off (a page of text, #166) are doubted before.
Since U129 (#115) that search also runs when one thing below 0.5 lies beside clear prints, when a print's picture is not where its type
has it (`inner_asymmetric`, below 0.6), or when a print is not as large as the others. Beside sure prints a card counts only at their
resolution (sides within 4 %, as a card of its own type or of theirs). All prints of a file share one resolution: when two thirds of the other
whole prints (at least two) agree on it within 1.5 % and a print is 4 % or more off its card's size there, a side of it lies on a shadow.
A card found there at the right size takes its place; otherwise it gets 0.7 at most and `size_implausible`. When the types change,
the resolution is measured again from the outlines.
Since U152 (#201) the prints' sizes come before the place of their pictures there (`typesOfOneScale`): of the types whose layout fits
a print within 5 mm, those are taken by which prints of at least two sizes have one resolution (2 %), when two thirds of the whole prints agree
and no other set of types has as many. A card with the corners of an unsure typed box (3 % of its longer side) does not make that box a wrong hint.
Since U154 it also runs when things were left out (`possible_missed`), and when an unsure print fills the scan: that one gives way to two such cards
or more in it, and with `possible_missed` the cards that lie free are added. At a trusted resolution it runs for no print at all, a hint, a part of a picture, and these two;
a card then counts only at its film type's size (6 %), its type stays, one that takes the place of a print split by guess stays at 0.55 with `touching_split`, and no notice about prints at an angle is given.
A print of 0.8 or more whose picture was only placed and whose shape another film type has is held at 0.70 (`film_type_uncertain`) when several prints were found at a
measured resolution and none of them shows its picture at the same one (3 %).
Since U157 an unsure print that fills the scan starts it only when its picture is not where its type has it (`inner_asymmetric`, `inner_prior_fallback`, `inner_circle_prior`), and not when one picture covers
45 % of the photo or more (`onePictureCoversMost`, on a copy of at most 400 px): one print with a margin, most of these files, has no room for another.
Since U133 (#167) the search also runs for a print up to 0.8 whose picture was not found and whose outline has the shape of another type's
picture (within 3 %): the picture of an Instax Wide has the shape of a whole Instax Mini. It gives way to a card whose picture lies just there (area
within 6 %, centre within 2 %). A card around a picture is looked for at the type's margins; for an Instax Wide also with the picture 1 mm
lower on the card (the place in the type table is approximate). Where nothing at 0.5 or more was found, cards that together
cover less than 4 % of the file are not taken: one is something in the picture of a cropped print (an Instax Mini is 7 % of an A4 scan).

## Confidence
Outer: contrast/noise (< 5 → ×0.3 `low_contrast`, < 10 → ×0.75), valid line fraction (< 0.6 → ×0.6
`refine_residual`), residual spread > 3 px ×0.8, unrefined sides ×0.6, rectangularity < 0.9 ×0.8, split ×0.55,
touching scan edge ≤ 0.8, single-print scan ≤ 0.8, no film type ×0.6, caps for `frame_not_visible` (0.3), `low_frame_contrast` and locked
sides (0.55). Inner: found edge count/strength, symmetry, full-resolution valid fraction. Combined = min(outer,
inner); < 0.6 low (must review), 0.6–0.85 medium, ≥ 0.85 high. A count different from the expected count adds
`count_mismatch` to every item and a scan warning (manual count only, see below). Reasons are machine-readable
strings.

## Print count (UX-01, since 0.7.0-alpha.1)
Each scan is counted **automatically** (default for new scans) or against a **manual** expected count (1–12).
The count never changes what is detected: no outline is made up to reach a number and no two objects are
merged; it only decides the `count_mismatch` warning.
- `DetectParams.expectedCount = 0` = automatic: no `count_mismatch`. The app passes 0 for automatic scans.
- `updateCountWarning(ScanRecord&)` re-derives `count_mismatch` (scan warning and item reasons) from the scan's
  current setting and its prints, without detecting again: switching automatic ↔ manual or changing the number
  updates the warning at once. The manual number is kept while the scan is automatic.
- Hints kept in both modes: low confidence (per print), `too_many_candidates` (more than `maxCount` = 12
  objects; the 12 largest are kept), `no_prints_found` (zero prints) and `possible_missed: N`.
- `prints_at_an_angle: N` (U135, #115), only without the perspective correction and without a trusted resolution: the search at any angle has seen N prints of a known
  type at 0.6 or more that were photographed at an angle, where no print of 0.5 or more was found. They are not returned, since that correction was not asked for.
  The search runs only where the first reading is unsure, so a photo without this warning can hold such prints, too.
  N is a lower bound: in a photo of some 49 prints the search saw one of them well enough, so the app says "at least".
  The app shows it above the "Correct perspective" button, which finds the prints, and then leaves out `no_prints_found`, whose text advises another background.
  When it sees such a print, what the search for upright cards left below 0.5 is dropped if it overlaps that print or is a part at the border of the photo (U136, #144).
- `possible_missed: N` counts objects that may be prints the detection left out:
  (a) components of the detection mask with 25–60 % of the smallest image area (Instax Mini 46 × 62 mm), centre
  outside every print — too large for dust, too small for any print (e.g. the visible part of a print whose frame
  matches the background); (b) **faint print-sized areas**: on a 1 mm grid, cell means compared with a quadratic
  background surface fitted to the 5 mm border band only (the detection's own background model also fits faint
  objects and hides them); cells with ΔE > max(1.5, 4·σ) outside the found prints (σ: median + robust spread of
  the border residuals), opened and closed with a 5 mm square, components of at least 60 % of the smallest image
  area that fill ≥ 70 % of their bounding rectangle. Corpus: faint prints filled 0.59–0.99 (those below 0.7 are
  not counted, but the other prints of the same scan still raise the hint); the one uneven background 0.57.
- Measured (`fkcli eval`, generated corpus of 24 scans): the 3 scans with missed (low-visibility) prints are all
  flagged without a count (`no_prints_found` or `possible_missed`), no complete scan is flagged; the owner's 4 real
  scans (1200 dpi single prints, an 800 dpi scan of four) have no `possible_missed`. `eval --enforce` requires
  both (`missed_scans_flagged_automatic == missed_scans`, `false_possible_missed == 0`).

## Without a usable resolution, and with grainy pixels

- **Types of nearly the same shape** (Instax Square, Polaroid 600): all prints of a file share one resolution. When all
  were taken for one type and more than half show another type's layout, with an outline of its shape (within 3 %), all
  get that type, and the resolution is the one their outlines then give (#131, #145). Each print has to
  fit the other layout better by 1 mm, or by 3 mm where it fits that by more than 2 mm: JPEG copies of a real scan show
  1.2 to 1.8 (#167). Prints that do not each show it are taken together (#180, U100): the layouts of the prints
  whose picture was found (one that fits neither layout within 5 is left out: a card the scan cuts) are summed, and
  when a third of the prints, at least two, are on average 1 mm nearer to another type of their shape, all
  get that type; a print that does not show it by itself gets 0.7 at most and `film_type_uncertain`. One print alone
  never decides this way, but one that is nearer to the other layout gets 0.7 at most (U129: of six cards on a table two showed their picture;
  it was more than half, and all six stayed Instax Squares, the two at 1.00). A single print between two layouts (within 0.5 mm) gives 0.7 at most and `film_type_uncertain`
  (#170). So does one whose picture was not measured while its outline fits two types; a single print that fills its
  file, or whose resolution was replaced, is checked the same way (#127, #131: a Polaroid 600 cut by the scan). A
  file that is one print, whose resolution was not known, also gives 0.7 at most when its picture is more than 5 %
  off its type's size (a Polaroid 600 in a white margin has the shape of an Instax Square). A file that is
  one print at a tag used as it is gives 0.7 at most when its outline is larger than its type's card by more than
  the size tolerance (U098: a crop inside a Polaroid 600 tagged 15 % too high is 2 and 5 mm larger than the Instax
  Square whose shape it has; an outline outside its card is not confirmed by the tag, one inside it is a print
  cropped inside its frame). A
  print that fills its file is round only when 35 % of the points of its picture's edge lie on the circle.
- **Known size of a cut card** (#180, U112): the search at an angle types a card by its shape and layout. In a file whose
  resolution a sure print confirms, a card that the file cuts off (`frame_cut_off`) and that is over 5 % larger than
  its type takes the type whose picture has the size found (to 6 %).
- **A file as one print needs a rectangle as picture** (#180, U112): when opposite sides of its picture differ by 3 % or
  more it is 0.7 at most, and it asks for the ground kept in reserve.
- **One print in a part of the file** (#180, U113): when the ground was read wide because something stands out along the
  border, and the reading gives a single print in less than half of the file, it asks for the ground kept in reserve.
- **Ground beside a sure print** (#180, U113): what the search at an angle finds up to the file's border is left out where
  the search for rectangles has a sure print without a mark inside the file that is up to 20 % smaller.
- **Margins of a cropped print** (#167, U114): one print that fills a file of unknown resolution. Its picture's size gives a
  scale for each film type of its shape. Cropping makes a margin narrower, never wider: when a margin is 1 mm wider than
  the type's and another type has all of them, the print is of that type (0.70 at most below 1.5 mm). Among the
  guesses that make the file one card, one whose picture was found goes before one whose picture was placed (not
  beside a round picture that was placed, and not when it was found with doubt and its margins say another type: U115).
- **One side cropped** (#167, U117): the same single print. Where at most one margin is the type's, and another type has
  three of them (0.6 mm; up to 1.0 mm more when the two sides beside the cropped one are within 0.4 mm of each other) with the fourth
  narrower, the print is of that type, at 0.70 unless its whole layout says so too. Among the guesses that make the file one
  card, a picture more than 4 % off its type's ratio does not replace one that is within 3.5 %.
- **Picture past its type's margin** (#167, U119): the same single print. The picture's edge is looked for where the film
  type has it. With a few millimetres cropped off a side it lies further out, and a line inside the picture is taken for it. The
  other three margins, when alike, give the paper's colour. Where at least 1.5 mm outside the edge taken is not of that colour,
  the side goes out to the first line of paper. A guess of the resolution that needed this counts as one whose picture was placed. The
  margin opposite the cropped one may be up to 1.6 mm narrower than the type's (a real Polaroid 600's picture is 81 mm high).
- **A pale sky** (#167, U123): the same single print, a side where no edge was found. The picture can have the paper's colour a few
  millimetres in, so its edge is looked for from the file's border: paper for at least 0.2 mm, then within 0.6 mm a line of which half
  is more than 0.6 of the usual limit off the paper's colour, at least 1.5 mm outside the place where the type has the picture.
  The paper is looked for from the first pixel on now, not from 0.3 mm on, for U119's rule too.
- **Margins of different shades** (#167, U127): U119's rule needs the paper's colour from the other three margins. Where these are 8 to 25 dE apart
  (light that falls off), paper is what lies within that spread of their median, so only a picture far darker is followed out.
- **A picture of another shape** (#167, U127): the same single print. Its picture's box 4 % off its type's shape, or for a Polaroid 600 a width of less
  than 0.945 or more than 1.012 of the height, holds the print at 0.70 (`inner_asymmetric`): a side of the box is wrong, or the type. Without a trusted tag a Polaroid 600 or an Instax Square then
  gets `film_type_uncertain`, too: that box told the two apart (U138, #127).
  So does a box of which two opposite sides differ by more than 2 % and 10 px (U133): one side lies on something in the picture.
- **The picture's shape** (#167, U120): the same single print, its picture found. A Polaroid 600's picture is 76.8 × 78.9 mm
  by the maker (0.973 as wide as high; 40 real prints: 0.968 to 0.980), an Instax Square's is a square (six real prints on the
  flatbed: 0.993 to 1.000, two photos of one: 0.999 and 1.002). A print of either type whose picture is 0.963 to 0.984 as wide as high, in margins at most 1.6 mm wider than a
  Polaroid's, is a Polaroid 600, and the rules for margins are not asked. An Instax Square whose picture is more than 2 % off a
  square is at 0.70. The type table still has 79 × 79 mm.
- **A square picture** (#167, U122): the same print, still a Polaroid 600 after the rules for margins, with a picture within 1 % of a
  square. Unless all its margins are within 1 mm of a whole Polaroid's, it is at 0.70, and where no margin is more than 1.2 mm wider than an
  Instax Square's, it is of the type as which the sides are cropped more alike (the most less the least cropped off a side). The two
  cards have one shape, and a square picture alone does not settle it: the data sheet of Polaroid's older 779 film gives 7.9 × 7.9 cm.
- **The whole file as a card** (#180, U121): with the option on, what the search at an angle finds is left out where a flat reading at
  0.20 or more has its picture there. Not where that reading is the whole file (97 % of its area), below 0.5 and not known to be one
  card, and the print at an angle is at 0.80 or more with its own picture found.
- **Small JPEG copies** (#167, U111): on a calm ground the weak limit is at its lowest, and in a copy of a messenger's
  size the JPEG's marks around the prints lie above it. When such a file is read at its own pixels (proxy scale 1)
  and its finished result has no sure print, leaves something out, or holds a print below 0.8 or a picture without its
  frame, the whole search is made again with the weak limit at 2, then 3 times its value. The new result is taken when
  its evidence is 0.2 more and every print that counted has something in its place; one print of the file's size
  gives way to several things only, and a trusted resolution may not change by more than 6 %. A new result that shows
  the same ends it. Not for a photo taken at an angle. Since U152 (#202) a print of 0.4 or more in whose place the new
  result has only a thing of no film type is put back, no surer than the new result's prints of its type.
- **Pale paper on a white lid in a JPEG** (#180, U110): the paper can be only 6 to 8 (ΔE) from the lid, and the narrow
  fit (pixels within 6 of the surface, two rounds) can stop halfway between the two. When it shows no calm ground
  (noise 1 to 3), the fit is made again with the range at 5 and four rounds. The result takes its place only when it
  is calm and at most 0.75 as noisy. Such a ground is kept in reserve (see below): the wide fit is read first, and
  the same marks ask for the narrow one as on a calm ground, except for one thing alone that has no film type or
  is one print of the file's size.
- **Pale prints cut off along the border** (#177, #180): when the narrow fit is not a calm ground, but less noisy
  than the wide one (noise below 3), it is kept in reserve. When the wide fit shows no print, a picture without
  its frame, one print of the file's size with its picture off its place, or leaves something out, the narrow one is read with the weak limit at 1, 1.2 and 1.4 times its
  value (a shade between two prints joins them at the lowest) and the reading with the highest summed confidence
  counts, if that is 0.5 above the wide one's. A print that was split in two by guess (`touching_split`) asks for
  the narrow fit as well (U100: an Instax Wide with a pale picture on a patterned ground, read as two Instax Mini).
  U101: so does a reading in which nothing has a film type (pictures alone are things of no type's size and
  carry no other mark; U103: at least two such things, since one thing alone is the scan's subject, a photo
  of one print or of none, and the three readings found nothing for it), and "its picture off its place" is asked of the one print of the file's size itself
  (a missing margin, a picture of another size than its type's): the mark for it is given only by the checks
  that follow the readings. A reading with more things than a scan can hold prints (`too_many_candidates`) does not
  ask (U109, #188: 5 s of 7 for nothing in a photo of 50 cards with a tag far too low). When the readings are compared, the halves of a print split by guess do not
  count against a reading that shows one print of a film type where two of them lie (their centres inside
  its outline): at 0.3 each they left that reading 0.4 ahead, below the 0.5 asked. One half found again as a
  print by itself takes nothing from the other (a table photo cut through a print: the reading with one
  doubtful Instax Mini at 0.58 is not taken for it).
- **A print cut by the scan's border, its picture placed** (`touches_scan_edge` with `inner_prior_fallback`,
  U101, #180) has its type from what is left of its outline alone. It is never surer than 0.7 of it
  (`film_type_uncertain`, `doubtCutPrintsWithoutAPicture`: a Polaroid 600 with 35 mm cut off is the size of
  an Instax Square), and where a scan has other prints it is left out when `typeAllByLayout` asks whether
  all prints were taken for one type: a Polaroid 600 cut to 66 mm is an Instax Mini at the resolution at
  which the whole ones are Instax Squares, and as a third type it kept them from being asked what their
  pictures show together. It gets their type, at 0.7 at most.
- **Pale prints beside a dark frame** (#181): one dark frame puts Otsu's threshold above its cap, so the strong
  limit is 20 and a pale card with a bright picture has no strong pixel. When the result leaves things out
  (`possible_missed`), a second reading takes 6σ_bg + 3 as the strong limit; it counts when its summed confidence
  is at least 0.5 higher.
- **Single pixels of a noisy ground** (#179): the ground's noise reaches the weak limit now and then. When more
  than 0.2 % of the proxy are weak pixels without a weak neighbour, the closing (0.6 mm, 7 px at 300 dpi) joins
  them to one area and that area joins the prints, so stage A drops them. Not on a ground with a noise of 2.2 ΔE
  or more: that is a picture or cloth, whose single pixels are part of its pattern (two photos without a print
  got a box of low confidence there).
- **A resolution that explains only some of the prints** (#178): without a usable tag the resolution is measured by
  guesses, the nearest to an A4 scan first, and the first guess whose prints are all sure ends the search. An Instax
  Square at 0.8 of its resolution is a Polaroid 600 to 2 mm, so in a scan 245 mm long two Instax Squares ended the
  search at 240 dpi while the Instax Wide beside them was no card there. When such a guess leaves a clean rectangle
  inside the scan (0.95 of it filled) with a card's shape (within 3 %) as no card, the search is held open for one
  guess only: one with every print sure that leaves no such rectangle. It takes the held guess's place when its
  score is higher. No other guess counts, so a scan with a card-shaped thing that is no print, or with prints of a
  format that is not known, is read as before.
- **A tag that still says something** (#180, U104): a tag below 150 dpi is not trusted, because 72 and 96 are what
  phones and exports write whatever the picture is. Any other such tag at which the file is a flatbed's size (60 to
  450 mm) was most likely divided with the pixels when a scan was made smaller, as a preview program does, and is
  right. It does not replace the measurement; it stands between two guesses. A guess within 10 % of it that shows a
  print of a film type lying whole in the scan goes before a guess further from it, unless that one shows 0.25 more
  of such prints (the summed confidence of the prints that do not touch the scan's border: what the border cuts has
  the size of what is left of it, and is a card of another type as easily). A real scan of four Polaroid 600 with 40
  or 65 mm cut off, 1000 px, tagged 103 dpi: the guess at 106 dpi showed the whole print and the cut one beside it
  (0.80 and 0.64), the guess at 132 dpi two or three sure Instax and ended the search; three fixture Instax Squares,
  1000 px, tagged 86 dpi: the guess at 75 dpi showed one Polaroid 600 (0.64) against one Instax Square at 90 dpi
  (0.42). With the tag wrong by 10 to 30 % either way, 320 small copies of fixture scans are read as before but one,
  which is read right. Two more things follow from such a tag: a file read as one print more than 20 % from it asks
  for the reserve readings below (at the tag the file is larger than any card), and a result that far from it which
  shows no print whole in the scan and sure (0.8) has its film types at 0.7 at most, with `film_type_uncertain`.
- **A scale a few % off** cuts a card in two or takes it for a neighbouring type (Instax Wide). When a print's picture was
  not found, only placed or off its place, or the types differ, each type of the sure outlines' shape (within 3 %) is
  tried at the resolution those outlines give; when most pictures were only placed, also at the one the first type
  implies. A reading is kept when all its prints are of that type and more pictures are found, or as many and surer.
  Prints of one type that together show their own layout (the sum above, 1 mm a print in their favour) rule the
  other types of their shape out: a reading as one of those counts only when its own prints turn it back into their
  type (#180, U100: a real scan of four Polaroid 600 with a side cut off was read as four Instax Square, two of
  them with outlines 5 mm off, because a fourth picture was found there).
- **A tag that was right after all**: in a JPEG of 150 dpi the first outlines take in the soft shadow around the cards
  and are 4 to 5 % too large, so the tag was "corrected". Before the pictures are looked for, the outlines are put on
  the paper's edges (stage B); when the cards then have their types' size at the tag within 1.2 % (median), the tag
  stays and the outlines on the edges are used. Measured on 39 made-up scans saved as JPEG, 137 prints: tags corrected
  without need 19 → 0, prints right in type and corners 84 → 92 (uncompressed: 95) (#168). Only for files read at full
  size by the proxy: the outlines of larger ones are true to 1 %.
- **A missing margin**: every film type leaves a margin on all four sides. A print with a side of its picture on the
  card's own edge (less than 0.3 of the type's narrowest margin away; not at the border of the scan) has a wrong
  outline or picture: 0.55 at most and `inner_asymmetric`; so has one whose picture's sides are 8 % or more off the
  type's. After a missing margin the picture is read again inside that outline, as in the search at an angle, also with
  the option off; the reading is taken when it is of the same type, has all margins, a picture of the type's size, no
  perspective and at least 0.7. For a single print without a trusted resolution the whole search at an angle runs, and
  its print may change the type, with corners within 8 % of the long side; the resolution follows. Measured on 360
  copies of single prints at 320 to 800 px: right types 340 → 350, wrong ones above 0.8 from 8 to 1 (#167).
- **Cards of one size**: a print whose picture was not found (`inner_prior_fallback`) gives 0.7 at most and
  `film_type_uncertain` when another type has a card of its size within 3 % (Polaroid 600 and Instax Wide), and always
  when it was photographed at an angle, where the card's own shape is only known to a few % (#168, #170).
- **Grain**: when a print is unsure (below 0.8, or filling the file with its picture out of place) or none is found,
  and half of the neighbouring proxy pixels differ by more than 1 of 255 or the file is at most 1000 px long (JPEG
  blocks do the same, #167), the search runs again on a proxy averaged twice over 3 × 3 pixels (not when the search at
  an angle found a print of 0.5 or more: its result is taken anyway). It counts when the summed confidence is at least
  0.5 higher; the scale check above follows on the chosen proxy. Large files are averaged by the proxy itself.
  Measured on 48 made-up files (1100 to 2100 px, noise of 3 levels, 120 prints): 95 right and sure, 25 without it; 702
  other files: one changed, for the better.
- **A single print inside a margin** that was read as the whole file is looked for once more: the sharp card, then the
  bright card on a strip of dark ground, whose edge is the step up to it, not the steeper one from the margin (#131).

## Known limits (measured, TEST-PLAN §4)
On a backing lighter than the paper, a paper edge that is itself darker than the paper by more than 0.3 of the
backing–paper luminance difference (a dirty or darkened edge) ends the paper early: that edge would be cut.
Generated and real scans do not show it; it is the price of excluding the shadow band (real-scan GT, U012).
A frame whose colour is within ΔE ≈ 4 of the background (black frame on a black backing) cannot be outlined
from pixels: the print is either contained conservatively and flagged, or missed with a count warning (manual
count) or a `possible_missed` / `no_prints_found` hint (automatic count) when its picture is dark too. Users are told to scan dark frames on a light backing (docs/HUMAN-VERIFICATION.md,
in-app hint).

## Ordering
Rows by clustering print centres on y (tolerance ½ median print height), left→right within a row.

## Re-detection (F17 H2, U039b)
Detecting a scan again never rebuilds its prints blindly (`fk/redetect.hpp`, `mergeRedetection`):
- New detections are matched to the current prints by the intersection over union of the Outers in scan
  coordinates (quads exactly, ellipses as 64-gons; `shapeIoU`), every pair with IoU ≥ `kRedetectMinIoU` = 0.5,
  best first, one partner each; ties go to the lower current index, then the lower new index. Prints on a flatbed
  do not overlap, so a print found again overlaps its old Outer far above 0.5 and a neighbour never reaches it.
- A matched print keeps its id, index, label, excluded flag, exports and relinks, final output, mask and
  strokes, library data and history; only automatic and template boundaries and an automatic upright are replaced
  (the app makes that one undo step), with the new film type, confidences and reasons. Boundaries edited by hand
  and an upright turned by hand (`ItemRecord::uprightSource` manual, set by every Turn This Print Upright) are
  kept unless the user ticks "also replace what was edited by hand"; replaced, they become automatic again. A
  print whose boundaries changed is no longer marked reviewed (W-12, #70: `reviewed` is a person's mark; detection
  never sets it, however confident); a new upright alone keeps the review flag. M-10: before 1.0.0-rc.3 the upright was always kept, so a wrong upright
  of an older detector survived Detect Again. Projects written before `uprightSource` existed read it as automatic
  (`docs/project-format.md` explains why).
- Prints not found again are reported with what they carry (`ItemDataSummary`: ratings, picks, labels, manual
  order, exports, relinks, final outputs, strokes, hand-edited boundaries and hand turns); the app removes them
  only after the user chose "Remove" (or keeps them with "Keep them", or discards the new result with "Cancel"). Choosing a file's photo source asks only when
  those prints carry something of the user's (RFC-0019).
- New detections get new ids and the smallest index not used by a kept print nor by a removed print that was
  exported (export file names carry the index, and relinking by file name uses it). Indices may therefore have
  gaps; the format is unchanged.

## Templates
`fk.template/1`: slots with relative quads (outer, inner), film type, DPI at creation. Applying: scale to the
new scan, then stage B snapping; snap offset > 1.5 mm lowers confidence.

## Determinism
No randomness; identical input → identical output on every platform (tests compare to tolerance 1e-6 px).
