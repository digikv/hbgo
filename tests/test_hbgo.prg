/* hbgo tests (hbcheck): hbmk2 -orun test_hbgo.prg ../hbgo.hbc ../../hbcheck/hbcheck.hbm && run */

STATIC FUNCTION Moves( h, cMoves )
   LOCAL c, a
   FOR EACH c IN hb_ATokens( cMoves, " " )
      IF ! Empty( c )
         a := hb_ATokens( c, "," )
         IF ! GO_PLAY( h, Val( a[ 1 ] ), Val( a[ 2 ] ) )
            RETURN .F.
         ENDIF
      ENDIF
   NEXT
RETURN .T.

STATIC FUNCTION StoneAt( h, x, y )
RETURN SubStr( GO_BOARD( h ), ( y - 1 ) * GO_INFO( h )[ 1 ] + x, 1 )

STATIC FUNCTION RandomMove( h, x, y )
   LOCAL n := GO_INFO( h )[ 1 ], nTry
   FOR nTry := 1 TO 60
      x := hb_RandomInt( 1, n )
      y := hb_RandomInt( 1, n )
      IF GO_LEGAL( h, x, y )
         RETURN .T.
      ENDIF
   NEXT
   x := y := 0
RETURN .F.

PROCEDURE Test_Capture_Corner()
   LOCAL h := GO_NEW( 9 )
   ASSERT Moves( h, "2,1 1,1 1,2" )
   ASSERT StoneAt( h, 1, 1 ) IS "."
   ASSERT GO_INFO( h )[ 5 ] IS 1
RETURN

PROCEDURE Test_Capture_Group()
   LOCAL h := GO_NEW( 9 )
   ASSERT Moves( h, "4,4 5,5 6,5 5,4 4,5 9,9 5,3 9,8 6,4 9,7 5,6" )
   ASSERT StoneAt( h, 5, 5 ) + StoneAt( h, 5, 4 ) IS ".."
   ASSERT GO_CHECK( h )
RETURN

PROCEDURE Test_Suicide()
   LOCAL h := GO_NEW( 9 )
   ASSERT Moves( h, "2,1 9,9 1,2" )
   ASSERT ! GO_LEGAL( h, 1, 1 )
   ASSERT ! GO_PLAY( h, 1, 1 )
   ASSERT GO_LEGAL( h, 5, 5 )
RETURN

PROCEDURE Test_Ko()
   LOCAL h := GO_NEW( 9 )
   ASSERT Moves( h, "2,1 3,1 1,2 2,2 2,3 4,2 9,9 3,3 3,2" )
   ASSERT StoneAt( h, 2, 2 ) IS "."
   ASSERT ! GO_LEGAL( h, 2, 2 ) MESSAGE "no immediate retake"
   ASSERT Moves( h, "9,8 9,7" )
   ASSERT GO_LEGAL( h, 2, 2 ) MESSAGE "retake after a threat"
RETURN

PROCEDURE Test_Passes()
   LOCAL h := GO_NEW( 9 )
   ASSERT Moves( h, "0,0 0,0" )
   ASSERT GO_INFO( h )[ 9 ] IS 2
RETURN

PROCEDURE Test_Random_Games_Consistent()
   LOCAL i, k, h, x, y, n
   FOR i := 1 TO 90
      n := { 9, 13, 19 }[ i % 3 + 1 ]
      h := GO_NEW( n )
      FOR k := 1 TO n * n * 2
         RandomMove( h, @x, @y )
         GO_PLAY( h, x, y )
         IF ! GO_CHECK( h )
            HC_Fail( "liberties wrong in game " + hb_ntos( i ) + ", move " + hb_ntos( k ) )
         ENDIF
      NEXT
   NEXT
RETURN

PROCEDURE Test_Undo()
   LOCAL h := GO_NEW( 9 ), aBoards := {}, i, x, y
   FOR i := 1 TO 60
      AAdd( aBoards, GO_BOARD( h ) )
      RandomMove( h, @x, @y )
      GO_PLAY( h, x, y )
   NEXT
   FOR i := 60 TO 1 STEP -1
      GO_UNDO( h )
      ASSERT GO_BOARD( h ) IS aBoards[ i ] MESSAGE "undo of move " + hb_ntos( i )
   NEXT
   ASSERT GO_INFO( h )[ 4 ] IS 0
   ASSERT ! GO_UNDO( h )
RETURN

PROCEDURE Test_Score()
   LOCAL h := GO_NEW( 9, 0 ), y, cDead
   /* walls: black column 2, white column 8; columns 3-7 neutral */
   FOR y := 1 TO 9
      GO_PLAY( h, 2, y )
      GO_PLAY( h, 8, y )
   NEXT
   ASSERT GO_SCORE( h ) IS 0
   GO_KOMI( h, 7.5 )
   ASSERT GO_SCORE( h ) IS -7.5
   GO_PLAY( h, 9, 9 )             /* black in white's column */
   GO_PLAY( h, 1, 5 )             /* white in black's column */
   cDead := Replicate( ".", 81 )
   cDead := Stuff( cDead, 4 * 9 + 1, 1, "x" )
   cDead := Stuff( cDead, 8 * 9 + 9, 1, "x" )
   ASSERT GO_SCORE( h, cDead ) IS -7.5
   ASSERT GO_DEADSTONES( h ) IS cDead MESSAGE "dead stones found by playouts"
   ASSERT GO_RESULT( h ) IS "W+7.5"
RETURN

PROCEDURE Test_PointNames()
   LOCAL x, y
   ASSERT GO_POINTNAME( 9, 1, 9 ) IS "A1"
   ASSERT GO_POINTNAME( 19, 9, 1 ) IS "J19" MESSAGE "no I"
   ASSERT GO_POINTNAME( 9, 0, 0 ) IS "pass"
   ASSERT GO_POINTPARSE( 19, "q16", @x, @y )
   ASSERT { x, y } IS { 16, 4 }
   ASSERT ! GO_POINTPARSE( 9, "K5", @x, @y )
RETURN

PROCEDURE Test_Sgf()
   LOCAL h := GO_NEW( 9 ), i, x, y, cText, a, h2, hProps, cDir := HC_TempDir()
   FOR i := 1 TO 30
      IF i == 12
         x := y := 0
      ELSE
         RandomMove( h, @x, @y )
      ENDIF
      GO_PLAY( h, x, y )
   NEXT
   cText := GO_SGFTEXT( h, { "PB" => "Ana", "PW" => "hbgo", "C" => "a ] b" } )
   a := GO_SGFREAD( cText )
   ASSERT a[ 1 ] IS 9
   ASSERT a[ 2 ] IS 7.5
   ASSERT a[ 3 ] IS GO_HISTORY( h )
   ASSERT a[ 4 ][ "PB" ] IS "Ana"
   ASSERT a[ 4 ][ "C" ] IS "a ] b"
   ASSERT GO_SGFSAVE( h, cDir + "g.sgf", { "PB" => "Ana" } )
   h2 := GO_SGFLOAD( cDir + "g.sgf", @hProps )
   ASSERT GO_BOARD( h2 ) IS GO_BOARD( h )
   ASSERT hProps[ "PB" ] IS "Ana"
   /* a file of another program: variations, a list property, line breaks */
   a := GO_SGFREAD( "(;FF[4]GM[1]SZ[13]KM[6.5]PB[X]AB[aa][bb]" + Chr( 10 ) + ;
                    ";B[dd];W[jj](;B[dj];W[jd])(;B[jd]))" )
   ASSERT a[ 1 ] IS 13
   ASSERT a[ 3 ] IS { { 4, 4 }, { 10, 10 }, { 4, 10 }, { 10, 4 } }
   ASSERT GO_SGFREAD( "no sgf" ) IS NIL
RETURN

PROCEDURE Test_Think()
   LOCAL h := GO_NEW( 9 ), a
   a := GO_THINK( h, 500 )
   ASSERT a[ 1 ] > 1000 MESSAGE "playouts: " + hb_ntos( a[ 1 ] )
   ASSERT GO_LEGAL( h, a[ 2 ], a[ 3 ] )
   ASSERT a[ 4 ] > 0.3 .AND. a[ 4 ] < 0.7 MESSAGE "an empty board is even: " + hb_ntos( a[ 4 ] )
RETURN

/* the engine finds a capture of a big group in atari */
PROCEDURE Test_Think_Capture()
   LOCAL h := GO_NEW( 9 ), a
   /* white 4 stones on row 5 (C5..F5), black around, the last liberty at G5 */
   ASSERT Moves( h, "3,4 3,5 4,4 4,5 5,4 5,5 6,4 6,5 3,6 9,1 4,6 9,2 5,6 9,3 6,6 9,4 2,5 9,6" )
   a := GO_THINK( h, 1000 )
   ASSERT { a[ 2 ], a[ 3 ] } IS { 7, 5 }
RETURN

PROCEDURE Test_Patterns_Switch()
   ASSERT GO_SETUP( "patterns" ) IS .T.
   ASSERT GO_SETUP( "patterns", .F. ) IS .T.
   ASSERT GO_SETUP( "patterns", .T. ) IS .F.
RETURN

PROCEDURE Test_Book_Symmetry()
   LOCAL h := GO_NEW( 9 ), h2, a, cDir := HC_TempDir()
   GO_BOOKCLEAR()
   ASSERT Moves( h, "3,3 7,7 7,3" )
   ASSERT GO_BOOKADD( h, 1 ) IS 3            /* black won */
   h2 := GO_NEW( 9 )
   a := GO_BOOKMOVES( h2 )
   ASort( a,,, {| x, y | x[ 1 ] * 100 + x[ 2 ] < y[ 1 ] * 100 + y[ 2 ] } )
   /* the empty board: the first move in all four corners */
   ASSERT a IS { { 3, 3, 1, 1 }, { 3, 7, 1, 1 }, { 7, 3, 1, 1 }, { 7, 7, 1, 1 } }
   /* after black 7,3 (a mirror of 3,3) white's answer is known mirrored: 3,7 */
   ASSERT Moves( h2, "7,3" )
   a := GO_BOOKMOVES( h2 )
   /* 3,7 lies on the diagonal this position is symmetric to: no other form */
   ASSERT a IS { { 3, 7, 1, 0 } } MESSAGE "white lost after 3,7"
   /* the same game again, white wins: 2 games */
   GO_BOOKADD( h, 2 )
   ASSERT GO_BOOKMOVES( GO_NEW( 9 ) )[ 1 ][ 3 ] IS 2
   /* a file: save, clear, load */
   ASSERT GO_BOOKSAVE( cDir + "b.book" )
   a := GO_BOOKSIZE()
   GO_BOOKCLEAR()
   ASSERT GO_BOOKSIZE() IS 0
   ASSERT GO_BOOKLOAD( cDir + "b.book" )
   ASSERT GO_BOOKSIZE() IS a
   ASSERT GO_BOOKMOVES( GO_NEW( 9 ) )[ 1 ][ 3 ] IS 2
   ASSERT ! GO_BOOKLOAD( cDir + "none.book" )
   /* another size: nothing known */
   ASSERT Empty( GO_BOOKMOVES( GO_NEW( 13 ) ) )
   GO_BOOKCLEAR()
RETURN

/* the book steers the search: a move that always lost is avoided */
PROCEDURE Test_Book_Steers()
   LOCAL h, i, a
   GO_BOOKCLEAR()
   h := GO_NEW( 9 )
   ASSERT Moves( h, "5,5" )
   FOR i := 1 TO 200
      GO_BOOKADD( h, 2 )                       /* tengen: lost 200 times */
   NEXT
   GO_SEED( 7 )
   a := GO_THINK( GO_NEW( 9 ), 300 )
   ASSERT !( a[ 2 ] == 5 .AND. a[ 3 ] == 5 ) MESSAGE "not tengen"
   GO_BOOKCLEAR()
RETURN

PROCEDURE Test_Features()
   LOCAL h := GO_NEW( 9 ), c, s, nn := 81, k
   ASSERT GO_NFEATURES() IS 10
   /* black E5 (5,5), white C3 (3,7): black to move */
   ASSERT Moves( h, "5,5 3,7" )
   c := GO_FEATURES( h, 0, .T. )
   ASSERT Len( c ) IS 10 * nn
   ASSERT Len( GO_FEATURES( h ) ) IS 10 * nn * 4 MESSAGE "float32"
   k := GO_MOVEINDEX( 9, 5, 5 ) + 1
   ASSERT SubStr( c, k, 1 ) IS Chr( 1 ) MESSAGE "own stone (black to move)"
   k := GO_MOVEINDEX( 9, 3, 7 ) + 1
   ASSERT SubStr( c, nn + k, 1 ) IS Chr( 1 ) MESSAGE "the opponent's stone"
   ASSERT SubStr( c, 7 * nn + k, 1 ) IS Chr( 1 ) MESSAGE "the last move"
   ASSERT SubStr( c, 8 * nn + k, 1 ) IS Chr( 0 ) MESSAGE "occupied: not legal"
   ASSERT SubStr( c, 9 * nn + 1, nn ) IS Replicate( Chr( 1 ), nn )
   /* every symmetry: the stones where GO_MOVEINDEX says */
   FOR s := 0 TO 7
      c := GO_FEATURES( h, s, .T. )
      ASSERT SubStr( c, GO_MOVEINDEX( 9, 5, 5, s ) + 1, 1 ) IS Chr( 1 )
      ASSERT SubStr( c, nn + GO_MOVEINDEX( 9, 3, 7, s ) + 1, 1 ) IS Chr( 1 )
      ASSERT Len( StrTran( SubStr( c, 1, 2 * nn ), Chr( 0 ) ) ) IS 2 MESSAGE "two stones in sym " + hb_ntos( s )
   NEXT
   ASSERT GO_MOVEINDEX( 9, 0, 0 ) IS 81 MESSAGE "pass"
   ASSERT GO_MOVEINDEX( 9, 1, 1, 1 ) IS 8 MESSAGE "mirrored: the top right corner"
   /* white C3 loses liberties: two left, then one */
   ASSERT Moves( h, "3,6 9,9 2,7" )
   c := GO_FEATURES( h, 0, .T. )
   ASSERT SubStr( c, 5 * nn + GO_MOVEINDEX( 9, 3, 7 ) + 1, 1 ) IS Chr( 1 ) MESSAGE "own group with two liberties (white to move)"
   ASSERT Moves( h, "9,8 4,7" )
   c := GO_FEATURES( h, 0, .T. )
   ASSERT SubStr( c, 3 * nn + GO_MOVEINDEX( 9, 3, 7 ) + 1, 1 ) IS Chr( 1 ) MESSAGE "own group in atari"
   ASSERT SubStr( c, 5 * nn + GO_MOVEINDEX( 9, 3, 7 ) + 1, 1 ) IS Chr( 0 )
   ASSERT GO_POLICY( h ) IS NIL MESSAGE "no network"
   ASSERT ! GO_SETPOLICY( NIL )
RETURN
