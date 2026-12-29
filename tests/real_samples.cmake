# Scott's own scans and photos (public with his consent, 2026-12-18; originals on branch testdata/real-2026-12).
# All are tagged 72 dpi, as WeChat and many exports write. Single prints cropped to the card must give one print
# of a film type (#99 had left them no score: they fell back to the 72 dpi tag), and photos with no print must give
# none, so the scan shows the "No prints found" triangle (#96).
# polaroid_22 (as received) and polaroid_93-1k (scaled copy) are Polaroid crops that were taken for an Instax
# Square or for part of the picture (#107).
# synthetic-instax-wide-margin-1k: an fkfixture print (seed 4025) with 5 % background around it, 72 dpi; the
# card itself, not the whole picture (#108).
# patterned-*: a friend's product shots of patterned and round-frame prints on a blurred copy of themselves
# (no people; public with the friend's consent, 2026-12-18), tagged 132 or 72 dpi as received (#97).
# raf-*: Scott's Fujifilm X-T4 re-photographs of Instax Square prints (on a laptop, keyboard in view),
# developed by LibRaw and scaled to 2k, no DPI tag (#115; originals on branch testdata/raw-2026-12).
# mosaic-0003-tag2p2x-1k: the same at half the size, tagged 2.2 times its real resolution (#138).
# mosaic-0003-tag2x-2k: Scott's four-print scan img20260702_0003 with the people pixelated (public with his
# consent; branch testdata/real-scans-0001), scaled to 2k and tagged at twice its resolution: one card's size
# at the tag, but four prints, not one in a wide margin (#133).
# synthetic-*-e5/e8: fixture renders in a 5 or 8 % margin, tagged with their true resolution: the card found at
# the tag stays, not "the whole file is one print" at a measured scale (#132; branch testdata/issue-132).
# synthetic-instax-mini-tag115: a fixture Instax Mini filling the file, tagged 15 % too high: a weak guess at the
# tag does not keep the measured reading out (#134). polaroid_23-1k: Scott's Polaroid filling the file, 1000 px,
# 72 dpi: no corner of the box lies outside the file (#135; "inside" = every outer corner within 2 px of it).
# synthetic-*-black-dark-*: black-frame fixture prints on a dark margin, true tag: the card's outline at the tag,
# not one print of another card at a measured scale or the whole file (#132; "nofill" = not "print fills the
# scan"; type "-" = any film type).
# synthetic-instax-wide-black-cream-e12: a dark picture in a black frame is no round picture area (#136).
# synthetic-polaroid-*-black-dark-e5: a picture as dark as its black frame, square and round: cards of one size, told
# apart by which shape separates the colours better (#136).
# synthetic-instax-wide-black-dark-u: such a print whose whole file has the shape of a Polaroid card: the card in it,
# not the file, is the print (#136).
# synthetic-polaroid-600-colour-dark-e18: a true tag rescaled by a first box 6 % too large (#137);
# -72dpi: the same pixels tagged 72 dpi (the refined card's shape gives the resolution).
# phone-*: Scott's phone photos of Polaroid 600 prints on wood and on glass, at an angle, scaled to 2k, no DPI tag
# (public with Scott's consent, 2026-12-25; branch testdata/phone-2026-12), detected with --perspective ("persp").
# In wood-3p-b two of the cards run out of the photo. bed: white paper on white bedding with a hard shadow, one
# corner outside the photo ("cutoff").
# photo-3-polaroid-600-1600: scans of Scott's Polaroid 600 prints on a made-up table, seen straight down, no DPI
# tag: not Instax Square (#145). synthetic-touching-*: fixture prints, two of them touching, true tag: not one
# card around the pair (#141). Both with --perspective ("anyangle").
# photo-border-nine-1807: the same prints on black, the lower border runs through the paper of the last three: the
# six whole ones are Polaroid 600, not halves of a cluster read as Instax Mini (#154).
# photo-white-table-1: one of them made up on a white table with a soft shadow, at an angle: the outline follows the
# card, not the shadow, which made it an Instax Square (#145, #150).
# photo-cut-picture-2304: the same prints on black, the last one's picture cut by the lower border: what is left of it
# looks like an Instax Wide and is left out, like the two beside it (#144).
# photo-corner-cut-1045: one print on black, a corner of its paper outside the photo, its picture complete (#154).
# photo-cut-picture-2304x2523: nine of them on black (the picture with a person pixelated), the last three cut by the
# lower border: the end of what looks like an Instax Wide is a line across a picture, and the paper goes on to the
# border on both sides of it: left out (#144).
# photo-two-cut-1200: four of them on grey (a person pixelated), two cut by the lower border: the upper half of one,
# the size of an Instax Mini, is left out as well (#144).
# mosaic-0003-500-tag800: a 500 px copy with its scanner's 800 dpi tag, at which the whole file is 16 mm long: the tag is
# not believed (#167).
# mosaic-0001-1800-q80: pale frames on white in a JPEG whose coarse colours make the ground noisy (#138; people
# pixelated).
# mosaic-0001-1200-q50, -3200-q50: the same without a resolution: real Polaroid 600 cards, whose picture is smaller than the
# published 79 x 79 mm, are not taken for Instax Square (#167).
# mosaic-0001-3300-q90-tag1200: made smaller with the scanner's tag kept; no print was found (#170).
# synthetic-ramp-ground-light: a ground that darkens by 80 levels; a print was cut in two (#170).
# mosaic-0001-1800-q30: coarse JPEG colours that look like a ground of two levels (#170).
# synthetic-instax-square-white-white-72dpi: its margins lie between the measured layouts (#170).
# synthetic-two-level-ground-150dpi, -light: fixture prints on a sheet that ends inside the scan (#138, #170).
# synthetic-150dpi-q85, -tag-right: a print whose picture was not found is no sure Polaroid 600 or Instax Wide ("placedunsure" =
# every such print at 0.7 or less), and its right resolution tag stays (#168).
# synthetic-page-of-text-1400: a sheet with lines of text on a dark ground is no sure print (#166).
# photo-small-cards-1800: prints of 285 px on wood (a person pixelated): one outline comes out 7 % too large, and is
# no surer of its film type than the others ("allunsure" = with --perspective, every print below 0.6; #142).
# synthetic-six-black-mini-200dpi: fixture scan (seed 29, no. 24), six black Instax Mini on black: the sixth is not
# found, and no part of it is taken for a print at an angle (#142).
# patterned-491-1400: the pattern's edge beside the card's is no bent side (#155; "straight" = with --perspective,
# not at an angle).
# synthetic-polaroid-600-white-320: a small file whose picture was measured as wide as the card, and typed Instax
# Square at 1.00; the search at an angle finds both its margins (#167).
# raf-7435-margin-grey-1000: such a re-photograph cut to the card and set into a grey margin: the card, not the file
# (#131; branch testdata/issue-131).
# #180, the same scan cut along other sides; the pale frames were lost with the ground, or the shade between two
# prints joined them. mosaic-0001-right-1000-q88: a 5.6 mm strip of the right two is left, the left two are whole;
# mosaic-0001-bottom-1200-q88: 10 mm cut off at the bottom; mosaic-0001-lower-1000-q96: the lower half
# mosaic-0001-cut-900-q88: the same scan with its left edge cut off, through the frames of two prints, tagged 96 dpi:
# prints along the border are no second level of the ground (#177).
# U100 (#180), the same scan cut along other sides, scaled to 1000 px, no resolution: real Polaroid 600 were taken
# for Instax Square, by the order of the guesses of the scan's size or by a reading at the outlines' scale that
# scored higher; together the prints show their layout. mosaic-0001-bottom5-1000-q90: 5 mm cut off at the bottom;
# -right95-: 95 mm at the right, the left two prints are whole; -top10-: 10 mm at the top; -left95-: 95 mm at the
# left, right before too (its reading at the outlines' scale is made with the ground the scan was read with).
# synthetic-striped-ground-wide-150dpi: fixture prints (seed 14) on a dark striped ground: an Instax Wide with a pale
# picture was read as two Instax Mini, split by guess; the narrow ground shows one card (U100).
# synthetic-instax-square-black-margin-1800: a fixture Instax Square with a black frame in a margin, tagged 72 dpi:
# one print alone is not given another type by the rule for several prints (U100; right before too).
# U101 (#180), three more cuts of that scan: mosaic-0001-bottom25-1000-q90 (25 mm off the bottom: its pictures were
# found without their frames, as things of no film type at a resolution 27 % off), -left50-1000-q90 (50 mm off the
# left: the whole file was one Instax Mini; now its two whole Polaroid 600 and what is left of a third print) and
# -left55-1500-q88 (55 mm off the left at 1500 px: one Instax Mini again, with no margin missing and a picture that
# is not an Instax Mini's size). All three are read with the narrow ground now.
# synthetic-wood-ground-wide-150dpi: fixture prints (seed 14) on a dark wood ground: the halves of an Instax Wide
# split by guess no longer count against the reading that shows it whole.
# mosaic-0001-left40-1000-notag (the Mac round's cut, 40 mm off the left, its tag taken off): the print cut to
# 66 mm, an Instax Mini at 132 dpi, kept the two whole ones Instax Squares. mosaic-0001-left65-1000-tag103 (the
# Mac round's cut 65 mm off the left with its true tag of 103 dpi): two Instax Squares at 0.80 at 132 dpi before
# U104. (The left 40 mm cut with its tag and synthetic-instax-square-three-1000-tag86 are read by test_detection
# alone: their first item is a thing of no film type, which this list cannot say.) mosaic-0001-bottom40-5600-q55
# (40 mm off the bottom, 5600 px): the cut print, an Instax Square's size, is not sure of a type (0.7 at most).
# U106 (#180): mosaic-0001-left65-1000-notag (that cut with its tag taken off) and mosaic-0001-top35-1000-tag120 (35 mm
# off the top, tagged with about its true resolution): the picture's edge of the print at the border lies a fifth of a
# pixel beyond the margin's window. mosaic-0001-2400-q30-tag247: the whole scan, one print unsure of its type (0.7).
# (Since U106 the first item of mosaic-0001-left40-1000-notag is a thing of no film type; test_detection reads it.)
set(cases
  "mosaic-0001-left65-1000-notag.jpg|2|polaroid_600"
  "mosaic-0001-top35-1000-tag120.jpg|2|polaroid_600"
  "mosaic-0001-2400-q30-tag247.jpg|4|polaroid_600"
  "mosaic-0001-bottom25-1000-q90.jpg|2|polaroid_600"
  "mosaic-0001-left50-1000-q90.jpg|3|polaroid_600"
  "mosaic-0001-left55-1500-q88.jpg|2|polaroid_600"
  "synthetic-wood-ground-wide-150dpi.jpg|4|polaroid_600"
  "mosaic-0001-left65-1000-tag103.jpg|2|polaroid_600"
  "mosaic-0001-bottom40-5600-q55.jpg|4|polaroid_600"
  "mosaic-0001-bottom5-1000-q90.jpg|4|polaroid_600"
  "mosaic-0001-right95-1000-q90.jpg|2|polaroid_600"
  "mosaic-0001-top10-1000-q90.jpg|4|polaroid_600"
  "mosaic-0001-left95-1000-q90.jpg|2|polaroid_600"
  "synthetic-striped-ground-wide-150dpi.jpg|4|polaroid_600"
  "synthetic-instax-square-black-margin-1800.jpg|1|instax_square"
  "mosaic-0001-cut-900-q88.jpg|4|polaroid_600"
  "mosaic-0001-right-1000-q88.jpg|2|polaroid_600"
  "mosaic-0001-bottom-1200-q88.jpg|4|polaroid_600"
  "mosaic-0001-lower-1000-q96.jpg|2|polaroid_600"
  "synthetic-polaroid-600-white-320.jpg|1|polaroid_600|-"
  "raf-7435-margin-grey-1000.jpg|1|instax_square|nofill"
  "synthetic-instax-wide-black-dark-u.jpg|1|instax_wide|nofill"
  "synthetic-polaroid-600-black-dark-e5.jpg|1|polaroid_600"
  "synthetic-polaroid-round-black-dark-e5.jpg|1|polaroid_round"
  "mosaic-0001-1200-q50.jpg|4|polaroid_600"
  "mosaic-0001-3200-q50.jpg|4|polaroid_600"
  "mosaic-0001-3300-q90-tag1200.jpg|4|polaroid_600"
  "mosaic-0001-1800-q30.jpg|4|polaroid_600"
  "synthetic-instax-square-white-white-72dpi.jpg|1|instax_square"
  "synthetic-two-level-ground-light.jpg|4|instax_square"
  "synthetic-ramp-ground-light.jpg|4|instax_square"
  "synthetic-two-level-ground-150dpi.jpg|4|polaroid_600"
  "synthetic-150dpi-q85.jpg|4|polaroid_600|placedunsure"
  "synthetic-150dpi-tag-right.jpg|4|polaroid_600|placedunsure"
  "mosaic-0001-1800-q80.jpg|4|polaroid_600"
  "mosaic-0003-500-tag800.jpg|4|polaroid_600"
  "synthetic-page-of-text-1400.jpg|1|-|allunsure"
  "photo-two-cut-1200.jpg|2|polaroid_600|persp"
  "photo-cut-picture-2304x2523.jpg|6|polaroid_600|anyangle"
  "photo-small-cards-1800.jpg|14|-|allunsure"
  "synthetic-six-black-mini-200dpi.jpg|4|-|anyangle"
  "patterned-491-1400.jpg|1|polaroid_round|straight"
  "photo-corner-cut-1045.jpg|1|polaroid_600|cutoff"
  "photo-cut-picture-2304.jpg|5|polaroid_600|anyangle"
  "photo-white-table-1.jpg|1|polaroid_600|persp"
  "photo-border-nine-1807.jpg|6|polaroid_600|anyangle"
  "phone-wood-3p-a-2k.jpg|3|polaroid_600|persp"
  "phone-wood-3p-b-2k.jpg|3|polaroid_600|persp"
  "phone-glass-1p-2k.jpg|1|-|persp"
  "phone-bed-1p-2k.jpg|1|polaroid_600|cutoff"
  "photo-3-polaroid-600-1600.jpg|3|polaroid_600|anyangle"
  "synthetic-touching-instax-square-1500.jpg|3|instax_square|anyangle"
  "polaroid_21.jpg|1"
  "polaroid_13-2k.jpg|1"
  "polaroid_22.jpg|1|polaroid_600"
  "polaroid_93-1k.jpg|1|polaroid_600"
  "synthetic-instax-wide-margin-1k.jpg|1|instax_wide"
  "decoy-32810014-2k.jpg|0"
  "decoy-32820016-2k.jpg|0"
  "decoy-32840024-2k.jpg|0"
  "patterned-491-2k.jpg|1|polaroid_round"
  "patterned-492-2k.jpg|1|polaroid_600"
  "patterned-494-2k.jpg|1|polaroid_round"
  "patterned-496-2k.jpg|1|polaroid_600"
  "raf-7431-2k.jpg|1|instax_square"
  "raf-7435-2k.jpg|1|instax_square"
  "mosaic-0003-tag2x-2k.jpg|4|polaroid_600"
  "mosaic-0003-tag2p2x-1k.jpg|4|polaroid_600"
  "synthetic-polaroid-round-black-grey-e5.jpg|1|polaroid_round"
  "synthetic-instax-wide-white-white-e8.jpg|1|instax_wide"
  "synthetic-instax-mini-tag115.jpg|1|instax_mini|inside"
  "polaroid_23-1k.jpg|1|polaroid_600|inside"
  "synthetic-instax-mini-black-dark-e18.jpg|1|instax_mini|nofill"
  "synthetic-polaroid-600-black-dark-e12.jpg|1|polaroid_600|nofill"
  "synthetic-instax-wide-black-cream-e12.jpg|1|instax_wide"
  "synthetic-polaroid-600-colour-dark-e18.jpg|1|polaroid_600"
  "synthetic-polaroid-600-colour-dark-e18-72dpi.jpg|1|polaroid_600")
foreach(c IN LISTS cases)
  string(REPLACE "|" ";" parts "${c}")
  list(GET parts 0 file)
  list(GET parts 1 want)
  set(flags "")
  if(c MATCHES "(persp|cutoff|anyangle|allunsure|straight)$")
    set(flags "--perspective")
  endif()
  execute_process(COMMAND "${FKCLI}" detect "${DATA}/${file}" --expected 0 ${flags} OUTPUT_VARIABLE out RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${file}: fkcli detect failed (${rc})")
  endif()
  string(JSON n LENGTH "${out}" items)
  if(NOT n EQUAL want)
    message(FATAL_ERROR "${file}: ${n} prints (expected ${want})")
  endif()
  if(want EQUAL 0)
    # #154: said with the option on as well
    execute_process(COMMAND "${FKCLI}" detect "${DATA}/${file}" --expected 0 --perspective OUTPUT_VARIABLE any)
    foreach(result IN ITEMS out any)
      string(JSON warnings GET "${${result}}" warnings)
      if(NOT warnings MATCHES "no_prints_found")
        message(FATAL_ERROR "${file}: no_prints_found is missing (${result})")
      endif()
    endforeach()
  endif()
  if(want GREATER 0)
    string(JSON type GET "${out}" items 0 filmType)
    if(type STREQUAL "")
      message(FATAL_ERROR "${file}: the print has no film type")
    endif()
    list(LENGTH parts nparts)
    if(nparts GREATER 2)
      list(GET parts 2 wantType)
      if(NOT wantType STREQUAL "-" AND NOT type STREQUAL wantType)
        message(FATAL_ERROR "${file}: film type ${type} (expected ${wantType})")
      endif()
    endif()
    if(nparts GREATER 3)
      list(GET parts 3 check)
    else()
      set(check "")
    endif()
    if(check STREQUAL "nofill")
      string(JSON reasons GET "${out}" items 0 reasons)
      if(reasons MATCHES "print_fills_scan")
        message(FATAL_ERROR "${file}: the whole file was taken as the print")
      endif()
    endif()
    if(check STREQUAL "persp")
      string(JSON reasons GET "${out}" items 0 reasons)
      if(NOT reasons MATCHES "perspective")
        message(FATAL_ERROR "${file}: not recognised as photographed at an angle")
      endif()
    endif()
    if(check STREQUAL "placedunsure")
      string(JSON warnings GET "${out}" warnings)
      if(warnings MATCHES "dpi_rescaled")
        message(FATAL_ERROR "${file}: a right resolution tag was changed")
      endif()
      math(EXPR last "${n} - 1")
      foreach(k RANGE ${last})
        string(JSON confidence GET "${out}" items ${k} confidence)
        string(JSON reasons GET "${out}" items ${k} reasons)
        if(reasons MATCHES "inner_prior_fallback" AND confidence GREATER 0.7001)
          message(FATAL_ERROR "${file}: a print whose picture was not found is sure (${confidence})")
        endif()
      endforeach()
    endif()
    if(check STREQUAL "allunsure")
      math(EXPR last "${n} - 1")
      foreach(k RANGE ${last})
        string(JSON confidence GET "${out}" items ${k} confidence)
        if(NOT confidence LESS 0.6)
          message(FATAL_ERROR "${file}: a small print is sure (${confidence})")
        endif()
      endforeach()
    endif()
    if(check STREQUAL "straight")
      string(JSON reasons GET "${out}" items 0 reasons)
      if(reasons MATCHES "perspective")
        message(FATAL_ERROR "${file}: a straight print was taken for one at an angle")
      endif()
    endif()
    if(check STREQUAL "cutoff")
      string(JSON reasons GET "${out}" items 0 reasons)
      if(NOT reasons MATCHES "frame_cut_off")
        message(FATAL_ERROR "${file}: the card runs out of the photo, which was not noticed")
      endif()
    endif()
    if(check STREQUAL "inside")
      execute_process(COMMAND "${FKCLI}" info "${DATA}/${file}" OUTPUT_VARIABLE info)
      string(JSON w GET "${info}" width)
      string(JSON h GET "${info}" height)
      math(EXPR w2 "${w} + 2")
      math(EXPR h2 "${h} + 2")
      foreach(k RANGE 3)
        string(JSON x GET "${out}" items 0 outer points ${k} 0)
        string(JSON y GET "${out}" items 0 outer points ${k} 1)
        if(x LESS -2 OR y LESS -2 OR x GREATER w2 OR y GREATER h2)
          message(FATAL_ERROR "${file}: corner ${k} (${x}, ${y}) lies outside the ${w} x ${h} file")
        endif()
      endforeach()
    endif()
  endif()
  message(STATUS "${file}: ${n} prints")
endforeach()
