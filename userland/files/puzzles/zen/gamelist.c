#include "puzzles.h"
extern const game blackbox;
extern const game bridges;
extern const game cube;
extern const game dominosa;
extern const game fifteen;
extern const game filling;
extern const game flip;
extern const game flood;
extern const game galaxies;
extern const game guess;
extern const game inertia;
extern const game keen;
extern const game lightup;
extern const game loopy;
extern const game magnets;
extern const game map;
extern const game mines;
extern const game net;
extern const game netslide;
extern const game pattern;
extern const game pearl;
extern const game pegs;
extern const game range;
extern const game rect;
extern const game samegame;
extern const game signpost;
extern const game singles;
extern const game sixteen;
extern const game slant;
extern const game solo;
extern const game tents;
extern const game towers;
extern const game tracks;
extern const game twiddle;
extern const game undead;
extern const game unequal;
extern const game unruly;
extern const game untangle;
const game *gamelist[] = {
    &blackbox,
    &bridges,
    &cube,
    &dominosa,
    &fifteen,
    &filling,
    &flip,
    &flood,
    &galaxies,
    &guess,
    &inertia,
    &keen,
    &lightup,
    &loopy,
    &magnets,
    &map,
    &mines,
    &net,
    &netslide,
    &pattern,
    &pearl,
    &pegs,
    &range,
    &rect,
    &samegame,
    &signpost,
    &singles,
    &sixteen,
    &slant,
    &solo,
    &tents,
    &towers,
    &tracks,
    &twiddle,
    &undead,
    &unequal,
    &unruly,
    &untangle,
};
const int gamecount = sizeof(gamelist) / sizeof(gamelist[0]);
