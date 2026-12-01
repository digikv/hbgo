# hbgo

The game of Go for [Harbour](https://harbour.github.io/): the rules, an engine that plays,
SGF files, and a book that learns openings from finished games. The engine is written in C,
without dependencies.

```harbour
LOCAL h := GO_NEW( 9, 7.5 ), a

GO_PLAY( h, 5, 5 )                   // black E5 (column 5, row 5 from the top)
a := GO_THINK( h, 2000 )             // white thinks 2 s
GO_PLAY( h, a[ 2 ], a[ 3 ] )
? GO_POINTNAME( 9, a[ 2 ], a[ 3 ] ), "chance", a[ 4 ]
```

A game in text mode that uses it is in [Harbour-CUI](https://github.com/digikv/Harbour-CUI),
`samples/go`.

## The engine

A Monte Carlo tree search (MCTS) with RAVE: from the position the engine plays thousands
of fast games to the end (about 20 000 a second on 9x9 on one core) and chooses the move
that wins most often. This was the method of the strong programs before neural
networks (MoGo, Fuego, Pachi). In those quick games:

- captures and escapes from atari are played first,
- then good shapes around the last move: 3x3 patterns (hane, cuts, edge shapes),
- then random moves, but not into its own eyes and not into a self-atari of a group.

The tree starts with knowledge of Go: captures and saving groups first, good shapes,
the third and the fourth line in the opening, not the first line.

**Effect of the patterns:** 16 of 20 games won against the same engine without them
(9x9, 0.3 s a move).

It plays 9x9 well against beginners and casual players. 19x19 is harder for this method.

## The book: learning from games

On its own, MCTS forgets everything when a game ends. The book remembers it. After a game,
`GO_BOOKADD()` counts every opening position and the move played there as won or lost.
The positions are stored in one of their 8 symmetric forms, so a lesson learned in one
corner applies in all four. In the next searches these counts are a prior. A move that
lost often is tried less, and one that won is tried first.

```harbour
GO_BOOKLOAD( "9x9.book" )
...                                  // a game
GO_BOOKADD( h, IIF( lBlackWon, 1, 2 ) )
GO_BOOKSAVE( "9x9.book" )
```

`tools/gobook.prg` fills a book from SGF games of masters, or by self-play. It can also
show what the book knows about a position:

```
gobook sgf 19x19.book D:\games\pro
gobook selfplay 9x9.book 500 1000 9
gobook show 9x9.book 9 E5 C3
```

## Build and use

```
git clone https://github.com/digikv/hbgo
cd hbgo && hbmk2 hbgo.hbp && cd ..

hbmk2 mygame.prg hbgo/hbgo.hbc
```

Tested with Harbour 3.2 on Windows (MinGW) and Linux (gcc 64-bit).

## Functions

Points: `nX` is the column 1..N from the left, `nY` the row 1..N from the top, and `0, 0` is
a pass. Colors: 1 black, 2 white.

| | |
|---|---|
| `GO_NEW( nSize [, nKomi ] )` | a new game, 5..19, komi 7.5 |
| `GO_PLAY( h, nX, nY )` | plays for the player to move; `.F.` when not legal |
| `GO_LEGAL( h, nX, nY )` | occupied, suicide, ko and repeated positions (superko) are not |
| `GO_UNDO( h )` | takes the last move back |
| `GO_INFO( h )` | `{ nSize, nKomi, nToMove, nMoves, nCapsByBlack, nCapsByWhite, nLastX, nLastY, nPasses }` |
| `GO_BOARD( h )` | N*N characters row by row: `.` `X` (black) `O` (white) |
| `GO_HISTORY( h )` | `{ { nX, nY }, ... }` |
| `GO_KOMI( h [, nKomi ] )` | reads / sets komi |
| `GO_THINK( h, nMillis [, lNew ] )` | `{ nPlayouts, nX, nY, nWinrate, nVisits }` for the player to move; `lNew := .F.` continues the last search (a UI can think in steps) |
| `GO_OWNER( h, nPlayouts )` | for each point -1 (white) .. 1 (black): who owns it at the end |
| `GO_DEADSTONES( h [, nPlayouts ] )` | the dead stones, `"x"` in an N*N string |
| `GO_SCORE( h [, cDead ] )` | area score (Chinese rules) black - white - komi, dead stones removed |
| `GO_RESULT( h [, cDead ] )` | `"B+3.5"`, `"W+0.5"` |
| `GO_POINTNAME( nSize, nX, nY )` | `"E5"` (no I in the columns), `"pass"` |
| `GO_POINTPARSE( nSize, cName, @nX, @nY )` | `"q16"` -> 16, 4 |
| `GO_SGFREAD( cText )` | the main line of an SGF game: `{ nSize, nKomi, aMoves, hProps }` |
| `GO_SGFLOAD( cFile [, @hProps ] )` | a game from an SGF file |
| `GO_SGFTEXT( h [, hProps ] )`, `GO_SGFSAVE( h, cFile [, hProps ] )` | a game as SGF |
| `GO_BOOKADD( h, nWinner [, nMoves ] )` | learns the game's opening |
| `GO_BOOKMOVES( h )` | `{ { nX, nY, nGames, nWins }, ... }` known in the position |
| `GO_BOOKLOAD( cFile )`, `GO_BOOKSAVE( cFile )`, `GO_BOOKSIZE()`, `GO_BOOKCLEAR()` | |
| `GO_SETUP( cOption [, lValue ] )` | `"patterns"`, `"book"`: on (`.T.`) or off |
| `GO_SEED( n )` | the random numbers |
| `GO_CHECK( h )` | checks the engine's liberty counts against a recount (for tests) |

## Tests

```
cd tests
hbmk2 -orun test_hbgo.prg ../hbgo.hbc ../../hbcheck/hbcheck.hbm && run
hbmk2 match.prg ../hbgo.hbc && match 20 300 9
```

The tests use [hbcheck](https://github.com/digikv/hbcheck). They cover:

- the rules (captures, ko, suicide);
- 90 random games checked move by move against a recount;
- undo, scoring, SGF, the book and its symmetries;
- that the engine finds a capture.

`match` plays the engine against itself with and without patterns.

## Plans

- Pattern weights learned from master games.
- A neural network as the guide of the search (the AlphaGo way), with the hbnn library.

## License

The same license as Harbour: GPL 2 or later, with the Harbour exception, which allows linking
into programs under any license (see `LICENSE.txt`).

## Support

This library is developed in my spare time. If it helps you in your work, a voluntary donation to support further development is warmly appreciated:

- **PayPal:** `digikv@yahoo.com` ([donate](https://www.paypal.com/donate/?business=digikv%40yahoo.com&currency_code=EUR))
