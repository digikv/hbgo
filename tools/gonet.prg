/*
 * gonet - a policy network for hbgo, made with hbnn (github.com/digikv/hbnn):
 * which moves are worth searching. It learns the moves of strong players
 * (SGF games, e.g. the archives of CGOS, the computer Go server).
 *
 *   gonet data <folder> <name> [nMinRating=2500] [nMaxPositions=150000]
 *        name.x: the positions (planes as bytes, a random symmetry each),
 *        name.y: the moves played (bytes 0 .. 81)
 *   gonet train <name> <model.nn> [nEpochs=3] [nFilters=32] [nLayers=4]
 *        the last 5 % of the positions are kept for the test
 *   gonet match <model.nn> [nGames=20] [nMillis=300] [nDepth=2]
 *        the engine with the network (A) against the engine without it (B)
 *   gonet show <model.nn> [moves ...]
 *        what the network thinks of a position: gonet show m.nn E5 C3
 *
 *   hbmk2 gonet.prg ../hbgo.hbc ../../hbnn/hbnn.hbc
 */

#define BOARD   9

PROCEDURE Main( cCmd, ... )

   LOCAL a := hb_AParams()

   SWITCH Lower( hb_defaultValue( cCmd, "" ) )
   CASE "data"
      MakeData( ArgDef( a, 2, "." ), ArgDef( a, 3, "go9" ), Val( ArgDef( a, 4, "2500" ) ), Val( ArgDef( a, 5, "150000" ) ) )
      EXIT
   CASE "train"
      Train( ArgDef( a, 2, "go9" ), ArgDef( a, 3, "policy9.nn" ), Val( ArgDef( a, 4, "3" ) ), ;
             Val( ArgDef( a, 5, "32" ) ), Val( ArgDef( a, 6, "4" ) ) )
      EXIT
   CASE "match"
      Match( ArgDef( a, 2, "policy9.nn" ), Val( ArgDef( a, 3, "20" ) ), Val( ArgDef( a, 4, "300" ) ), Val( ArgDef( a, 5, "2" ) ) )
      EXIT
   CASE "show"
      Show( ArgDef( a, 2, "policy9.nn" ), a )
      EXIT
   OTHERWISE
      ? "gonet data <folder> <name> [nMinRating] [nMaxPositions]"
      ? "gonet train <name> <model.nn> [nEpochs] [nFilters] [nLayers]"
      ? "gonet match <model.nn> [nGames] [nMillis] [nDepth]"
      ? "gonet show <model.nn> [moves ...]"
      ErrorLevel( 1 )
   ENDSWITCH

RETURN

STATIC FUNCTION ArgDef( a, n, cDef )
RETURN IIF( Len( a ) >= n .AND. ! Empty( a[ n ] ), a[ n ], cDef )

/*----------------------------------------------------------- data */

STATIC PROCEDURE MakeData( cDir, cName, nMinRating, nMax )

   LOCAL aFiles := {}, cFile, a, h, m, nX, nY, nPos := 0, nGames := 0, nSkip := 0, s, i
   LOCAL hX := FCreate( cName + ".x" ), hY := FCreate( cName + ".y" ), aOrder

   IF hX == -1 .OR. hY == -1
      ? "cannot create", cName + ".x / .y"
      RETURN
   ENDIF
   CollectSgf( hb_DirSepAdd( cDir ), aFiles )
   ? hb_ntos( Len( aFiles ) ), "SGF files"
   /* the games in a random order: a limit takes them from all months */
   aOrder := Array( Len( aFiles ) )
   AEval( aOrder, {| x, n | HB_SYMBOL_UNUSED( x ), aOrder[ n ] := n } )
   FOR i := Len( aOrder ) TO 2 STEP -1
      s := hb_RandomInt( 1, i )
      m := aOrder[ i ]
      aOrder[ i ] := aOrder[ s ]
      aOrder[ s ] := m
   NEXT
   FOR EACH i IN aOrder
      cFile := aFiles[ i ]
      a := GO_SGFREAD( hb_MemoRead( cFile ) )
      IF a == NIL .OR. a[ 1 ] != BOARD .OR. Len( a[ 3 ] ) < 20 .OR. ;
         Val( hb_HGetDef( a[ 4 ], "BR", "0" ) ) < nMinRating .OR. Val( hb_HGetDef( a[ 4 ], "WR", "0" ) ) < nMinRating
         nSkip++
         LOOP
      ENDIF
      h := GO_NEW( BOARD, a[ 2 ] )
      FOR EACH m IN a[ 3 ]
         nX := m[ 1 ]
         nY := m[ 2 ]
         IF ! GO_LEGAL( h, nX, nY )
            EXIT
         ENDIF
         s := hb_RandomInt( 0, 7 )
         FWrite( hX, GO_FEATURES( h, s, .T. ) )
         FWrite( hY, Chr( GO_MOVEINDEX( BOARD, nX, nY, s ) ) )
         nPos++
         GO_PLAY( h, nX, nY )
      NEXT
      nGames++
      IF nGames % 500 == 0
         ? hb_ntos( nGames ), "games,", hb_ntos( nPos ), "positions"
      ENDIF
      IF nPos >= nMax
         EXIT
      ENDIF
   NEXT
   FClose( hX )
   FClose( hY )
   ? hb_ntos( nGames ), "games,", hb_ntos( nSkip ), "skipped,", hb_ntos( nPos ), "positions ->", cName + ".x / .y"

RETURN

STATIC PROCEDURE CollectSgf( cDir, aFiles )

   LOCAL f

   FOR EACH f IN hb_vfDirectory( cDir + hb_osFileMask(), "D" )
      IF "D" $ f[ 5 ]
         IF !( f[ 1 ] == "." .OR. f[ 1 ] == ".." )
            CollectSgf( cDir + f[ 1 ] + hb_ps(), aFiles )
         ENDIF
      ELSEIF Lower( hb_FNameExt( f[ 1 ] ) ) == ".sgf"
         AAdd( aFiles, cDir + f[ 1 ] )
      ENDIF
   NEXT

RETURN

/*----------------------------------------------------------- the network */

STATIC FUNCTION NewNet( nFilters, nLayers )

   LOCAL h := NN_MODEL( { GO_NFEATURES(), BOARD, BOARD } ), i

   FOR i := 1 TO nLayers
      NN_CONV2D( h, nFilters, 3 )
      NN_RELU( h )
   NEXT
   /* the head: 2 planes of 1 x 1, then every move (and pass) */
   NN_CONV2D( h, 2, 1 )
   NN_RELU( h )
   NN_FLATTEN( h )
   NN_DENSE( h, BOARD * BOARD + 1 )
   NN_COMPILE( h, "crossentropy", "adam", 0.001 )

RETURN h

STATIC PROCEDURE Train( cName, cModel, nEpochs, nFilters, nLayers )

   LOCAL cX := hb_MemoRead( cName + ".x" ), cY := hb_MemoRead( cName + ".y" )
   LOCAL nCols := GO_NFEATURES() * BOARD * BOARD, nRows, nTest, x, y, xTrain, yTrain, xTest, yTest, h, t

   nRows := Len( cY )
   IF nRows == 0 .OR. Len( cX ) != nRows * nCols
      ? "no data:", cName + ".x / .y"
      RETURN
   ENDIF
   x := NN_DATABYTES( cX, nCols, 1 )
   y := NN_DATAONEHOT( cY, BOARD * BOARD + 1 )
   cX := NIL
   nTest := Int( nRows / 20 )
   xTrain := NN_DATASLICE( x, 1, nRows - nTest )
   yTrain := NN_DATASLICE( y, 1, nRows - nTest )
   xTest := NN_DATASLICE( x, nRows - nTest + 1 )
   yTest := NN_DATASLICE( y, nRows - nTest + 1 )
   x := y := NIL
   NN_SEED( 1 )
   IF hb_FileExists( cModel ) .AND. ( h := NN_LOAD( cModel ) ) != NIL
      ? "goes on with", cModel
   ELSE
      h := NewNet( nFilters, nLayers )
   ENDIF
   ? NN_SUMMARY( h )
   ? hb_ntos( nRows - nTest ), "positions to learn,", hb_ntos( nTest ), "for the test"
   t := hb_MilliSeconds()
   NN_FIT( h, xTrain, yTrain, nEpochs, 64, {| e, l | ;
      QOut( "epoch", hb_ntos( e ), "loss", hb_ntos( Round( l, 4 ) ), ;
            "test: the strong move first", hb_ntos( Round( NN_EVALUATE( h, xTest, yTest )[ 2 ] * 100, 1 ) ) + "%", ;
            hb_ntos( Int( ( hb_MilliSeconds() - t ) / 1000 ) ) + " s" ), ;
      NN_SAVE( h, cModel ), .T. } )
   ? "saved", cModel

RETURN

/*----------------------------------------------------------- tests */

STATIC PROCEDURE Match( cModel, nGames, nMs, nDepth )

   LOCAL hNet := NN_LOAD( cModel ), aPred, i, h, a, nA := 0, lABlack, lA, cRes, nMoves, nWinner

   IF hNet == NIL
      ? "cannot load", cModel
      RETURN
   ENDIF
   aPred := NN_PREDICTOR( hNet )
   GO_SEED( hb_MilliSeconds() )
   ? "A: with", cModel, "(depth " + hb_ntos( nDepth ) + "), B: without,", hb_ntos( nGames ), "games,", hb_ntos( nMs ), "ms a move"
   FOR i := 1 TO nGames
      h := GO_NEW( BOARD, 7.5 )
      lABlack := i % 2 == 1
      nMoves := 0
      nWinner := 0
      DO WHILE GO_INFO( h )[ 9 ] < 2 .AND. nMoves < BOARD * BOARD * 3
         lA := ( GO_INFO( h )[ 3 ] == 1 ) == lABlack
         GO_SETPOLICY( IIF( lA, aPred, NIL ), 40, nDepth )
         a := GO_THINK( h, nMs )
         IF a[ 4 ] < 0.05 .AND. nMoves > BOARD * 2
            nWinner := 3 - GO_INFO( h )[ 3 ]
            EXIT
         ENDIF
         GO_PLAY( h, a[ 2 ], a[ 3 ] )
         nMoves++
      ENDDO
      GO_SETPOLICY( NIL )
      IF nWinner == 0
         cRes := GO_RESULT( h )
         nWinner := IIF( Left( cRes, 1 ) == "B", 1, 2 )
      ELSE
         cRes := IIF( nWinner == 1, "B", "W" ) + "+R"
      ENDIF
      IF ( nWinner == 1 ) == lABlack
         nA++
      ENDIF
      ? hb_ntos( i ), IIF( lABlack, "A black", "B black" ), cRes, "moves", hb_ntos( nMoves ), " A:", hb_ntos( nA ), "of", hb_ntos( i )
   NEXT
   ? "A won", hb_ntos( nA ), "of", hb_ntos( nGames ), "=", hb_ntos( Round( nA * 100 / nGames, 0 ) ) + "%"

RETURN

STATIC PROCEDURE Show( cModel, aArg )

   LOCAL hNet := NN_LOAD( cModel ), h := GO_NEW( BOARD ), i, x, y, a, aTop := {}, cB, r

   IF hNet == NIL
      ? "cannot load", cModel
      RETURN
   ENDIF
   FOR i := 3 TO Len( aArg )
      IF ! GO_POINTPARSE( BOARD, aArg[ i ], @x, @y ) .OR. ! GO_PLAY( h, x, y )
         ? "not a legal move:", aArg[ i ]
         RETURN
      ENDIF
   NEXT
   GO_SETPOLICY( NN_PREDICTOR( hNet ) )
   a := GO_POLICY( h )
   cB := GO_BOARD( h )
   /* the board with the network's percent on the empty points */
   FOR y := 1 TO BOARD
      r := Str( BOARD + 1 - y, 2 ) + " "
      FOR x := 1 TO BOARD
         i := ( y - 1 ) * BOARD + x
         r += IIF( SubStr( cB, i, 1 ) == ".", IIF( a[ i ] >= 0.01, Str( Min( 99, Round( a[ i ] * 100, 0 ) ), 3 ), "  ." ), ;
                   "  " + SubStr( cB, i, 1 ) )
         AAdd( aTop, { i, a[ i ] } )
      NEXT
      ? r
   NEXT
   ? "    A  B  C  D  E  F  G  H  J"
   ? "pass", hb_ntos( Round( ATail( a ) * 100, 1 ) ) + "%"
   ASort( aTop,,, {| p, q | p[ 2 ] > q[ 2 ] } )
   ? "best:"
   FOR i := 1 TO 5
      ?? " " + GO_POINTNAME( BOARD, ( aTop[ i ][ 1 ] - 1 ) % BOARD + 1, Int( ( aTop[ i ][ 1 ] - 1 ) / BOARD ) + 1 ) + ;
         " " + hb_ntos( Round( aTop[ i ][ 2 ] * 100, 1 ) ) + "%"
   NEXT

RETURN
