# Marked reflections: a visible made-up reflection that the default strength does not take (#157)

`polaroid_24-reflection.jpg` is `polaroid_24.jpg` of `testdata/real-2026-12` with light added in linear
light: a Gaussian spot, peak 0.06, sigma 15 % of the picture's width, centre (453, 628). Inside the
place where the picture is lifted by more than 8 of 255 levels the lift is 17 levels on average. The
box around that place is the mark `526,651,234,211`.

At 18c97c4:

```
fkcli export polaroid_24-reflection.jpg --out-dir o --what image --mode straighten --format png --bits 8 \
  --reduce-glare --glare-at "526,651,234,211"
```

gives the plain export with the note "no reflected light at the marked places"; so do the marks
`526,651,328,295` and `526,651,421,380`. With `--glare-strength 75` and `100` the reflection gets weaker
(difference to the export of the clean scan 4.1 levels, then 3.6 and 3.0).
