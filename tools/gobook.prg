/*
 * gobook - fills an hbgo book (what the engine knows of openings):
 *
 *   gobook selfplay <file.book> [nGames=100] [nMillis=500] [nSize=9]
 *        the engine plays itself; every game is counted (the book grows
 *        while it plays and steers the next games); saved after each game
 *   gobook sgf <file.book> <folder or file.sgf> [nSize]
 *        games of other players (masters): the moves of the main line
 *        counted for the result (RE[B+...] / RE[W+...]); games without a
 *        result are skipped
 *   gobook show <file.book> [nSize=9] [moves...]
 *        the known moves of a position: gobook show 9x9.book 9 E5 C3
 *
 *   hbmk2 gobook.prg ../hbgo.hbc
 */

PROCEDURE Main( cCmd, cBook, ... )

   LOCAL aArg := hb_AParams()

   IF Empty( cCmd ) .OR. Empty( cBook )
      ? "gobook selfplay <file.book> [nGames] [nMillis] [nSize]"
      ? "gobook sgf <file.book> <folder | file.sgf> [nSize]"
      ? "gobook show <file.book> [nSize] [moves ...]"
      ErrorLevel( 1 )
      RETURN
   ENDIF
   IF hb_FileExists( cBook ) .AND. ! GO_BOOKLOAD( cBook )
      ? "not an hbgo book:", cBook
      ErrorLevel( 1 )
      RETURN
   ENDIF
   ? "book", cBook + ":", hb_ntos( GO_BOOKSIZE() ), "entries"
   GO_SEED( hb_MilliSeconds() )
   SWITCH Lower( cCmd )
   CASE "selfplay"
      SelfPlay( cBook, Val( ArgDef( aArg, 3, "100" ) ), Val( ArgDef( aArg, 4, "500" ) ), Val( ArgDef( aArg, 5, "9" ) ) )
      EXIT
   CASE "sgf"
      FromSgf( cBook, ArgDef( aArg, 3, "." ), Val( ArgDef( aArg, 4, "0" ) ) )
      EXIT
   CASE "show"
      Show( Val( ArgDef( aArg, 3, "9" ) ), aArg )
      EXIT
   OTHERWISE
      ? "unknown command:", cCmd
      ErrorLevel( 1 )
   ENDSWITCH

RETURN

STATIC FUNCTION ArgDef( aArg, n, cDef )
RETURN IIF( Len( aArg ) >= n .AND. ! Empty( aArg[ n ] ), aArg[ n ], cDef )

STATIC PROCEDURE SelfPlay( cBook, nGames, nMs, nSize )

   LOCAL i, h, a, nMoves, cRes, nBlack := 0, nWinner

   FOR i := 1 TO nGames
      h := GO_NEW( nSize, 7.5 )
      nMoves := 0
      nWinner := 0
      DO WHILE GO_INFO( h )[ 9 ] < 2 .AND. nMoves < nSize * nSize * 3
         a := GO_THINK( h, nMs )
         IF a[ 4 ] < 0.05 .AND. nMoves > nSize * 2
            nWinner := 3 - GO_INFO( h )[ 3 ]       /* the player to move resigns */
            EXIT
         ENDIF
         GO_PLAY( h, a[ 2 ], a[ 3 ] )
         nMoves++
      ENDDO
      IF nWinner == 0
         cRes := GO_RESULT( h )
         nWinner := IIF( Left( cRes, 1 ) == "B", 1, 2 )
      ELSE
         cRes := IIF( nWinner == 1, "B", "W" ) + "+R"
      ENDIF
      nBlack += IIF( nWinner == 1, 1, 0 )
      GO_BOOKADD( h, nWinner )
      GO_BOOKSAVE( cBook )
      ? hb_ntos( i ), cRes, "moves", hb_ntos( nMoves ), " black won", hb_ntos( nBlack ), "of", hb_ntos( i ), ;
        " book", hb_ntos( GO_BOOKSIZE() )
   NEXT

RETURN

STATIC PROCEDURE FromSgf( cBook, cPath, nSize )

   LOCAL aFiles := {}, cFile, a, h, m, cRes, nGames := 0, nSkip := 0, nWinner

   IF hb_DirExists( cPath )
      CollectSgf( hb_DirSepAdd( cPath ), aFiles )
   ELSE
      AAdd( aFiles, cPath )
   ENDIF
   FOR EACH cFile IN aFiles
      a := GO_SGFREAD( hb_MemoRead( cFile ) )
      IF a == NIL .OR. a[ 1 ] < 5 .OR. a[ 1 ] > 19 .OR. ( nSize > 0 .AND. a[ 1 ] != nSize ) .OR. ;
         ! hb_HHasKey( a[ 4 ], "RE" ) .OR. !( Upper( Left( a[ 4 ][ "RE" ], 2 ) ) $ "B+|W+" ) .OR. ;
         hb_HHasKey( a[ 4 ], "AB" ) .OR. hb_HHasKey( a[ 4 ], "HA" ) .AND. Val( a[ 4 ][ "HA" ] ) > 0
         nSkip++                                   /* handicap games skipped */
         LOOP
      ENDIF
      cRes := Upper( a[ 4 ][ "RE" ] )
      nWinner := IIF( Left( cRes, 1 ) == "B", 1, 2 )
      h := GO_NEW( a[ 1 ], a[ 2 ] )
      FOR EACH m IN a[ 3 ]
         IF ! GO_PLAY( h, m[ 1 ], m[ 2 ] )
            EXIT
         ENDIF
      NEXT
      GO_BOOKADD( h, nWinner )
      nGames++
      IF nGames % 1000 == 0
         ? hb_ntos( nGames ), "games, book", hb_ntos( GO_BOOKSIZE() )
      ENDIF
   NEXT
   GO_BOOKSAVE( cBook )
   ? hb_ntos( nGames ), "games counted,", hb_ntos( nSkip ), "skipped; book", hb_ntos( GO_BOOKSIZE() ), "entries"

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

STATIC PROCEDURE Show( nSize, aArg )

   LOCAL h := GO_NEW( nSize ), i, x, y, a, m

   FOR i := 4 TO Len( aArg )
      IF ! GO_POINTPARSE( nSize, aArg[ i ], @x, @y ) .OR. ! GO_PLAY( h, x, y )
         ? "not a legal move:", aArg[ i ]
         RETURN
      ENDIF
   NEXT
   a := GO_BOOKMOVES( h )
   ASort( a,,, {| p, q | p[ 3 ] > q[ 3 ] } )
   ? IIF( GO_INFO( h )[ 3 ] == 1, "Black", "White" ), "to play,", hb_ntos( Len( a ) ), "known moves"
   FOR EACH m IN a
      ? PadR( GO_POINTNAME( nSize, m[ 1 ], m[ 2 ] ), 6 ), Str( m[ 3 ], 8, 0 ), "games", ;
        Str( m[ 4 ] * 100 / m[ 3 ], 6, 1 ) + "% won"
      IF m:__enumIndex() >= 20
         EXIT
      ENDIF
   NEXT

RETURN
