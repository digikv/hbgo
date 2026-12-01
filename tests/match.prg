/* match.prg: the engine against itself with an option changed.
 *   hbmk2 match.prg ../hbgo.hbc && match [nGames] [nMillis] [nSize]
 * A plays with patterns, B without; colors alternate. */

PROCEDURE Main( cGames, cMillis, cSize )

   LOCAL nGames := Val( hb_defaultValue( cGames, "20" ) ), nMs := Val( hb_defaultValue( cMillis, "300" ) )
   LOCAL nSize := Val( hb_defaultValue( cSize, "9" ) ), i, h, a, nA := 0, lABlack, lA, cRes, nMoves

   GO_SEED( hb_MilliSeconds() )
   ? "A: patterns, B: no patterns,", hb_ntos( nGames ), "games,", hb_ntos( nMs ), "ms a move,", hb_ntos( nSize ) + "x" + hb_ntos( nSize )
   FOR i := 1 TO nGames
      h := GO_NEW( nSize, 7.5 )
      lABlack := i % 2 == 1
      nMoves := 0
      DO WHILE GO_INFO( h )[ 9 ] < 2 .AND. nMoves < nSize * nSize * 3
         lA := ( GO_INFO( h )[ 3 ] == 1 ) == lABlack
         GO_SETUP( "patterns", lA )
         a := GO_THINK( h, nMs )
         IF a[ 4 ] < 0.05 .AND. nMoves > nSize * 2
            EXIT                                   /* resigns */
         ENDIF
         GO_PLAY( h, a[ 2 ], a[ 3 ] )
         nMoves++
      ENDDO
      GO_SETUP( "patterns", .T. )
      IF GO_INFO( h )[ 9 ] < 2 .AND. nMoves < nSize * nSize * 3
         cRes := IIF( GO_INFO( h )[ 3 ] == 1, "W+R", "B+R" )
      ELSE
         cRes := GO_RESULT( h )
      ENDIF
      IF ( Left( cRes, 1 ) == "B" ) == lABlack
         nA++
      ENDIF
      ? hb_ntos( i ), IIF( lABlack, "A black", "B black" ), cRes, "moves", hb_ntos( nMoves ), " A:", hb_ntos( nA ), "of", hb_ntos( i )
   NEXT
   ? "A won", hb_ntos( nA ), "of", hb_ntos( nGames ), "=", hb_ntos( Round( nA * 100 / nGames, 0 ) ) + "%"

RETURN
