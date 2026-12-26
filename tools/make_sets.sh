#!/bin/bash
# set A: number of prints x tilt, wood, real Polaroid cards
cd /tmp/p1
for n in 1 2 3 4 6 9 12 16 20 30 42 50; do for t in 0 0.15 0.3; do
  python3 -I mk.py A/a_n${n}_t${t}.jpg --n $n --bg wood --tilt $t --rot 20 --seed $((n*7+1)) --frames real --quality 88
done; done
# set B: tables
for bg in grey white black checker stripes tiles floral quilt; do for n in 1 4 9; do for sd in 1 2; do
  python3 -I mk.py B/b_${bg}_n${n}_s${sd}.jpg --n $n --bg $bg --tilt 0.2 --rot 20 --seed $((sd*100+n)) --frames real --size 2304x3072 --quality 88
done; done; done
# set C: film types and frame colours
for ty in polaroid_600 polaroid_round instax_mini instax_square instax_wide; do for fr in white black colour; do for bg in wood grey; do
  python3 -I mk.py C/c_${ty}_${fr}_${bg}.jpg --n 4 --bg $bg --tilt 0.2 --rot 20 --seed 5 --types $ty --frames $fr --size 2304x3072 --quality 88 --quarter
done; done; done
# set D: nothing to find, and decoys
for bg in wood grey white black checker stripes tiles floral quilt; do
  python3 -I mk.py D/d_empty_${bg}.jpg --n 0 --bg $bg --tilt 0.2 --seed 3 --size 2304x3072 --quality 88
  python3 -I mk.py D/d_decoys_${bg}.jpg --n 0 --decoys 6 --bg $bg --tilt 0.2 --seed 4 --size 2304x3072 --quality 88
  python3 -I mk.py D/d_mixed_${bg}.jpg --n 3 --decoys 3 --bg $bg --tilt 0.2 --seed 6 --frames real --size 2304x3072 --quality 88
done
echo done > /tmp/p1/gen.done
