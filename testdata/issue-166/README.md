# A sheet of paper with text read as a sure print with --perspective (#166)

Made-up pictures without any print. At 26d2f60 `fkcli detect FILE --expected 0 --perspective` gives Instax Square 0.80
for `page-of-text-dark-1400.jpg` and Polaroid 600 0.80 for `page-of-text-wood-2000.jpg`, both without a reason;
`plain-sheet-dark-1400.jpg` gives Polaroid Round 0.45 (`inner_circle_prior`). Without the option nothing is above 0.45.
