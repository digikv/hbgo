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

Tested with Harbour 3.2 on Windows (MSVC 64-bit, MinGW) and Linux (gcc 64-bit).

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
| `GO_THINK( h, nMillis [, lNew ] )` | `{ nPlayouts, nX, nY, nWinrate, nVisits, nThreads }` for the player to move; `lNew := .F.` continues the last search (a UI can think in steps). The tree follows the moves played (`GO_PLAY`): a search with `.F.` after the opponent's move goes on with what was found under it (pondering); a tree half full keeps only that subtree |
| `GO_SETUP( "threads", n )` | the search in n threads (1; 0 = every processor): a tree a thread (root parallelization), their root counts summed. C threads (`gothread.c`): the program needs no `-mt`. 8 threads on an 8-thread CPU: 4.4x the playouts of one. `GO_SETUP( "cpus" )` = the processors |
| `GO_OWNER( h, nPlayouts )` | for each point -1 (white) .. 1 (black): who owns it at the end |
| `GO_DEADSTONES( h [, nPlayouts ] )` | the dead stones, `"x"` in an N*N string |
| `GO_SCORE( h [, cDead ] )` | area score (Chinese rules) black - white - komi, dead stones removed |
| `GO_RESULT( h [, cDead ] )` | `"B+3.5"`, `"W+0.5"` |
| `GO_POINTNAME( nSize, nX, nY )` | `"E5"` (no I in the columns), `"pass"` |
| `GO_POINTPARSE( nSize, cName, @nX, @nY )` | `"q16"` -> 16, 4 |
| `GO_SGFREAD( cText )` | the main line of an SGF game: `{ nSize, nKomi, aMoves, hProps }` |
| `GO_SGFLOAD( cFile [, @hProps ] )` | a game from an SGF file |
| `GO_SGFTEXT( h [, hProps ] )`, `GO_SGFSAVE( h, cFile [, hProps ] )` | a game as SGF |
| `GO_GAMESAVE( h [, cDir, hProps ] )` | the game as a new SGF file in `cDir` (`games`) named by the date and time: a program can keep every game played, to learn from them later |
| `GO_BOOKADD( h, nWinner [, nMoves ] )` | learns the game's opening |
| `GO_BOOKMOVES( h )` | `{ { nX, nY, nGames, nWins }, ... }` known in the position |
| `GO_BOOKLOAD( cFile )`, `GO_BOOKSAVE( cFile )`, `GO_BOOKSIZE()`, `GO_BOOKCLEAR()` | |
| `GO_SETUP( cOption [, lValue ] )` | `"patterns"`, `"book"`: on (`.T.`) or off |
| `GO_SETPOLICY( aPredictor \| NIL [, nWeight, nDepth ] )` | a policy network the search asks for new nodes down to `nDepth` moves from the root (default 2) (`NN_PREDICTOR()` of hbnn) |
| `GO_POLICY( h )` | the network's probabilities of the moves, `N*N + 1` (the last one: pass) |
| `GO_FEATURES( h [, nSym, lBytes ] )` | the position as input planes of a network (float32 or bytes) in one of 8 symmetries |
| `GO_NFEATURES()`, `GO_MOVEINDEX( nSize, nX, nY [, nSym ] )` | the number of planes (10); the output of a move (0 .. N*N, pass N*N) |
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

## A policy network

A neural network can tell the search which moves are worth looking at, the way AlphaGo
did. hbgo does not depend on a network library. It takes any C function through
`GO_SETPOLICY()`, and [hbnn](https://github.com/digikv/hbnn) gives one:

```harbour
GO_SETPOLICY( NN_PREDICTOR( NN_LOAD( "policy9.nn" ) ) )
```

The network sees the position as 10 planes from the side to move:

- own stones, the opponent's stones, and empty points;
- groups with one and with two liberties, for each side;
- the last move;
- the legal moves;
- the board.

Its outputs are the moves and pass. For every new node near the root (by default down to 2 moves deep), the search adds the
network's opinion as a prior: by default worth 40 playouts. The best move counts as 9 wins
of 10, and moves the network does not believe in count as 3 of 10.

`tools/gonet.prg` (hbgo + hbnn) makes one from SGF games of strong players:

```
gonet data D:\cgos\9x9 go9 2500          positions of games with both ratings 2500+
gonet train go9 policy9.nn 2 24 3        2 epochs, 24 filters, 3 convolution layers
gonet match policy9.nn 20 300            with the network against without
gonet show policy9.nn E5 C3              the network's view of a position
```

**Results** (9x9, 0.3 s a move, MSVC 64-bit). The data were 9 292 games of the
[CGOS](http://www.yss-aya.com/cgos/) server from October 2026, with both players rated 2500+.
They gave 541 196 positions, each in one of 8 symmetries. The network has 26 016
parameters: 3 convolution layers with 24 filters.

| network | learned | the strong move first | won against no network |
|---|---|---|---|
| 150 000 positions, 2 epochs | 10 min | 35.4 % | 12 of 20 (60 %) asked everywhere, 22 of 30 (73 %) down to depth 2, 16 of 30 (53 %) down to depth 3 |
| 514 000 positions, 3 epochs | 83 min | 43.2 % | 23 of 30 (77 %) down to depth 2, 24 of 30 (80 %) down to depth 3 |

The second network is in `nets/policy9.nn` (9x9; it needs hbnn):

```harbour
GO_SETPOLICY( NN_PREDICTOR( NN_LOAD( "hbgo/nets/policy9.nn" ) ) )
```

A call of the network takes about 0.6 ms, the time of about 12 playouts. Asked at
every node, it halves the search. Near the root its advice is worth that price.

## Plans

- A value network (who is winning) beside the policy.
- Pattern weights learned from master games.

## License

The same license as Harbour: GPL 2 or later, with the Harbour exception, which allows linking
into programs under any license (see `LICENSE.txt`).

## Support

This library is developed in my spare time. If it helps you in your work, a voluntary donation to support further development is warmly appreciated:

- **PayPal:** `digikv@yahoo.com` ([donate](https://www.paypal.com/donate/?business=digikv%40yahoo.com&currency_code=EUR))
