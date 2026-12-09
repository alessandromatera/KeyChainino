/*
 * tunes.mjs — the KC-USB Pictures firmware's tunes: one for every built-in picture (it plays when the picture
 * arrives and when A or B makes it come alive), one for each trick a child's drawing does, and the wake and
 * sleep jingles. Melodic only, no noise. The generator (../gen.mjs) turns them into the piezo's byte format
 * (src/sound.h), checked there.
 *
 * Notation, tokens split by spaces:
 *   T<bpm>         the tempo, quarter notes a minute (120 at the start); from here on
 *   C6, F#6, Bb5   a note: the name, # or b, an octave 5..8 (the piezo sings best in 6 and 7)
 *   :<n>           after a note or R: its length in 16ths (2, an eighth, when left out)
 *   R              a rest
 *
 * The melodies are traditional songs and classical pieces long out of copyright (named beside each),
 * or our own. Keep each short: about 1.5 to 3 seconds, so a child flipping fast hears each picture's start.
 */

export const TUNES = {
  /* faces */
  smile: 'T150 C7 E7 G7 E7 C7 D7 E7 C7:4',                           // a happy hello (ours)
  heart: 'T110 E7 D#7 E7 D#7 E7 B6 D7 C7 A6:6',                        // Beethoven, Für Elise
  silly: 'T180 C7:1 B6:1 C7:1 B6:1 C7:2 G6 E6 C6:4',                    // a giggle (ours)

  /* shapes: as many notes as the shape has sides (ours) */
  circle: 'T200 C6 D6 E6 F6 G6 A6 B6 C7 B6 A6 G6 E6 C6:4',
  square: 'T140 C6:3 E6:3 G6:3 C7:3 G6:4',
  triangle: 'T140 C6:3 F6:3 A6:3 C7:6',
  rectangle: 'T150 C6:4 E6:2 G6:4 E6:2 C7:6',
  diamond: 'T150 G6 C7 G7 C7 G6:4',
  oval: 'T190 E6 F6 G6 A6 B6 C7 B6 A6 G6 F6 E6:4',
  pentagon: 'T150 C6:3 D6:3 E6:3 G6:3 A6:3 C7:4',
  hexagon: 'T160 C6 D6 E6 F#6 G#6 A#6 C7:6',
  plus: 'T120 G6:4 C7:4 G6:2 C7:6',

  /* sky and nature */
  sun: 'T140 G6 E6 D6 C6 D6 E6 G6 E6 D6 C6 D6:2 E6:6',                  // Grieg, Morning Mood
  moon: 'T130 E6 E6 G6:6 E6 E6 G6:6 E6 G6 C7:4 B6:4',              // Brahms, Lullaby
  star: 'T120 C6 C6 G6 G6 A6 A6 G6:4',                                 // Twinkle, Twinkle, Little Star
  cloud: 'T130 G6:3 E6:3 G6 G6 E6:4 A6 G6 E6:4',             // Rain, Rain, Go Away
  rainbow: 'T170 C6 D6 E6 F6 G6 A6 B6 C7:6',                           // seven colours (ours)
  flower: 'T170 C6:4 E6 G6 E6:4 F6 A6 F6:4 G6:6',                      // a waltz (ours)
  snowman: 'T150 E6 E6 E6:4 E6 E6 E6:4 E6 G6 C6:3 D6:1 E6:6',           // Jingle Bells
  tree: 'T110 C6:2 F6:3 F6:1 F6:4 G6:2 A6:3 A6:1 A6:4',                 // O Tannenbaum

  /* animals */
  cat: 'T130 G6:1 E6:5 R:2 G6:1 E6:5 R:2 A6:1 F6:1 E6:6',               // two meows (ours)
  dog: 'T150 G6:3 A6:1 G6 F6 E6 C6 C6 D6 G5 G5 C6:4',                   // Oh Where Has My Little Dog Gone
  bunny: 'T160 C7:1 R:1 G6:1 R:1 C7:1 R:1 G6:1 R:1 E7:1 R:1 G7:4',      // hop, hop (ours)
  pig: 'T150 G6 G6 G6 D6 E6 E6 D6:4 B6 B6 A6 A6 G6:4',                  // Old MacDonald Had a Farm
  fish: 'T180 C7 G6 E6 G6 C7 E7 C7 G6 E6:4',                           // bubbles (ours)
  bird: 'T160 G7:1 E7:1 G7:1 E7:1 R:2 C7 D7 E7 G7:4',                   // a chirp (ours)
  duck: 'T150 C6 D6 E6 F6 G6:4 G6:4 A6 A6 A6 A6 G6:6',                  // Alle meine Entchen
  frog: 'T150 C6 C7 C6 C7 G6:2 R:2 G6 C7:4',                           // leaps (ours)
  turtle: 'T100 C6:4 D6:4 E6:4 G6:8',                              // slow and steady (ours)
  snail: 'T90 G6:6 E6:6 C6:8',                               // slower still (ours)
  butterfly: 'T190 E6 G6 C7 G6 E6 G6 C7 E7 C7:4',                       // fluttering (ours)
  bee: 'T150 E7:1 D#7:1 D7:1 C#7:1 D7:1 C#7:1 C7:1 B6:1 C7:1 C#7:1 D7:1 C#7:1 D7:1 D#7:1 E7:4', // Rimsky-Korsakov, Flight of the Bumblebee
  owl: 'T110 A6:4 F6:6 R:2 A6:2 F6:2 F6:6',                            // hoo, hoo (ours)
  dino: 'T170 B6 C#7 D7 E7 F#7 D7 F#7:4 F7 C#7 F7:4 E7 C7 E7:4',        // Grieg, In the Hall of the Mountain King
  zebra: 'T160 C6:3 C6:1 G6:2 C6:3 C6:1 G6:2 E6:3 E6:1 C7:4',           // a gallop (ours)
  lion: 'T140 C6:1 C#6:1 D6:1 D#6:1 E6:1 F6:1 F#6:1 G6:4 R:2 G6 C6:6',  // a roar (ours)
  tiger: 'T130 E6 R E6 R G6 F#6:4 R:2 E6 B6:6',                        // sneaking (ours)
  monkey: 'T170 C6:4 C6:2 D6:4 D6:2 E6:2 G6:2 E6:2 C6:4',               // Pop Goes the Weasel
  elephant: 'T120 C6:4 G5:2 G5:2 C6:4 G5:2 G5:2 E6:8',                  // heavy steps (ours)
  giraffe: 'T130 C6:3 G6:3 C7:3 G7:6',                                 // up and up (ours)
  unicorn: 'T190 C7 E7 G7 C8:4 G7 E7 C7:6',                            // magic (ours)
  snake: 'T140 E6:1 F6:1 E6:1 F6:1 E6:1 F6:1 E6:2 D#6:2 E6:6',          // slithering (ours)
  penguin: 'T150 C6 G5 C6 G5 C6 E6 G6:4',                              // waddling (ours)
  sheep: 'T150 E6 D6 C6 D6 E6 E6 E6:4 D6 D6 D6:4 E6 G6 G6:4',           // Mary Had a Little Lamb
  octopus: 'T180 C6 D6 E6 F6 G6 A6 B6 C7:4',                           // eight arms, eight notes (ours)
  whale: 'T110 G5:4 C6:4 E6:8 D6:6',                                    // a whale's song (ours)
  ladybug: 'T150 E7 C7 E7 C7 D7 G6 D7:4',                              // (ours)

  /* toys */
  ball: 'T160 C7:1 R:3 C7:1 R:2 C7:1 R:1 C7:1 C7:1 C7:1 G6:4',          // a bounce, faster and faster (ours)
  car: 'T150 G6 G6 R:2 C6 E6 G6 C7:4',                                 // honk, honk, off (ours)
  train: 'T160 C6 E6 C6 E6 G6:2 G6:2 C7:4 A6:2 F6:4',                   // choo-choo and the whistle (ours)
  plane: 'T160 C6 E6 G6 C7 E7 G7:6',                                   // take-off (ours)
  rocket: 'T180 C7 B6 A6 G6 F6 E6 D6 C6 R:2 C6 C7:6',                   // counting down, lift-off (ours)
  boat: 'T130 C6:3 C6:3 C6:2 D6:1 E6:3 E6:2 D6:1 E6:2 F6:1 G6:6',       // Row, Row, Row Your Boat
  balloon: 'T110 C6:3 D6:3 E6:3 G6:3 C7:8',                            // floating up (ours)
  robot: 'T150 C7:1 R:1 C7:1 R:1 G6:2 E7:2 C7:4',                      // beep, boop (ours)
  house: 'T120 C6 E6 G6 E6 F6 D6 C6:4',                                // home again (ours)
  teddy: 'T100 E6:3 G6:1 E6:2 C6:2 D6:3 F6:1 D6:4',                    // a hug (ours)
  book: 'T130 E6 F6 G6 C7 B6 G6 A6:4',                                 // once upon a time (ours)
  crown: 'T130 G6 C7:2 C7:1 C7:1 E7:3 C7:1 G7:6',                      // a fanfare (ours)
  castle: 'T130 C7 G6 C7 E7 G7:4 E7:2 G7:6',                           // trumpets (ours)
  kite: 'T150 C6 E6 G6 E6 A6 F6 C7:6',                                 // up on the wind (ours)
  truck: 'T150 C6 C6 E6 G6 G6 E6 C6:2 G5:2 C6:4',                      // rolling along (ours)

  /* food */
  apple: 'T150 C7 E7 C7:2 G6:4',                                       // crunch (ours)
  icecream: 'T110 D6:1 D#6:1 E6:2 C7:4 E6:2 C7:4 E6:2 C7:6',            // Joplin, The Entertainer
  cake: 'T130 G6:3 G6:1 A6:4 G6:4 C7:4 B6:8',                           // Happy Birthday to You
  lollipop: 'T150 E7 G7 E7 C7 D7:4 G6:4',                              // sweet (ours)
  gift: 'T150 G6 C7 C7 D7 C7 B6 A6:2 A6:2',                            // We Wish You a Merry Christmas
  note: 'T160 E6 E6 F6 G6 G6 F6 E6 D6 C6 C6 D6 E6 E6:3 D6:1 D6:4',     // Beethoven, Ode to Joy
};

/* The tricks a child's drawing does, in the firmware's order (art/pictures.mjs FX): a tune each (ours). */
export const FX_TUNES = {
  hop: 'T150 C7:3 G6:3 E7:3 C7:3 G7:4',
  jelly: 'T160 E6:1 G6:1 E6:1 G6:1 E6:1 G6:1 E6:1 G6:1 C7:4 G6:4',
  sparkle: 'T170 C7 G7 E7 C8 G7 E7:4 C8:4',
  wave: 'T170 C6 E6 G6 C7 G6 E6 C6 E6 G6 C7:4',
  flip: 'T150 C7 G6 E6 C6:3 E6 G6 C7:4',
  beat: 'T120 C6:2 G6:3 R:3 C6:2 G6:3 R:3 C7:4',
  burst: 'T180 C6 E6 G6 C7 E7 G7 C8:3 R:1 G6 C7:4',
  spin: 'T190 C7 E7 G7 E7 C7 E7 G7 C8:4',
};

/* The board waking up, and going to sleep (ours). */
export const WAKE_TUNE = 'T170 C7 E7 G7 C8:4';
export const SLEEP_TUNE = 'T130 G7 E7 C7 G6:6';
/* B turns the sound back on: a short rising chirp (turning it off is silent) */
export const SOUND_ON_TUNE = 'T200 G7 C8:3';
