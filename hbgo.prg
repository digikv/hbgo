/*
 * hbgo.prg - the Harbour side of hbgo: SGF files, the dead stones at the
 * end of a game, the result, names of points ("E5").
 *
 *   GO_SGFREAD( cText )               -> { nSize, nKomi, aMoves, hProps } or NIL
 *        the main line of an SGF game; aMoves { { nX, nY }, ... }, 0, 0 pass;
 *        hProps the properties of the root ("PB", "PW", "RE", ...)
 *   GO_SGFLOAD( cFile [, @hProps ] )  -> hGame or NIL (a move not legal: the
 *        game up to it)
 *   GO_SGFTEXT( hGame [, hProps ] )   -> cSgf
 *   GO_SGFSAVE( hGame, cFile [, hProps ] ) -> lOk
 *   GO_DEADSTONES( hGame [, nPlayouts ] ) -> cDead (for GO_SCORE)
 *   GO_RESULT( hGame [, cDead ] )     -> "B+3.5", "W+0.5"
 *   GO_POINTNAME( nSize, nX, nY )     -> "E5" (columns A..T without I), "pass"
 *   GO_POINTPARSE( nSize, cName, @nX, @nY ) -> lOk
 *
 * Copyright 2026 Srdjan Dragojlovic. License: the Harbour license (GPL 2 or
 * later with the Harbour exception), see LICENSE.txt
 */

#define LETTERS     "ABCDEFGHJKLMNOPQRST"

FUNCTION GO_SGFREAD( cText )

   LOCAL nPos := 1, nEnd, cProp, cVal, nSize := 19, nKomi := 0, aMoves := {}
   LOCAL hProps := { => }, lMoves := .F., c, cLast := ""

   IF ! HB_ISSTRING( cText ) .OR. ! "(" $ cText
      RETURN NIL
   ENDIF
   hb_HCaseMatch( hProps, .F. )
   DO WHILE nPos <= Len( cText )
      c := SubStr( cText, nPos, 1 )
      DO CASE
      CASE c == "("
         /* the main line: always the first variation */
         nPos++
      CASE c == ")"
         /* the end of the first variation: the main line is complete */
         EXIT
      CASE c == "["
         /* a value of the last property (also a list: AB[aa][bb]) */
         nEnd := nPos + 1
         DO WHILE nEnd <= Len( cText ) .AND. !( SubStr( cText, nEnd, 1 ) == "]" )
            IF SubStr( cText, nEnd, 1 ) == "\"
               nEnd++
            ENDIF
            nEnd++
         ENDDO
         cVal := StrTran( SubStr( cText, nPos + 1, nEnd - nPos - 1 ), "\]", "]" )
         cProp := cLast
         DO CASE
         CASE cProp == "SZ"
            nSize := Val( cVal )
         CASE cProp == "KM"
            nKomi := Val( cVal )
         CASE cProp == "B" .OR. cProp == "W"
            lMoves := .T.
            AAdd( aMoves, SgfPoint( cVal, nSize ) )
         OTHERWISE
            IF ! lMoves .AND. ! Empty( cProp ) .AND. ! hb_HHasKey( hProps, cProp )
               hProps[ cProp ] := cVal
            ENDIF
         ENDCASE
         nPos := nEnd + 1
      CASE IsUpper( c )
         cLast := ""
         DO WHILE nPos <= Len( cText ) .AND. IsAlpha( SubStr( cText, nPos, 1 ) )
            IF IsUpper( SubStr( cText, nPos, 1 ) )
               cLast += SubStr( cText, nPos, 1 )
            ENDIF
            nPos++
         ENDDO
      OTHERWISE
         nPos++
      ENDCASE
   ENDDO

RETURN { nSize, nKomi, aMoves, hProps }

/* "dd" -> { 4, 4 }; "" or "tt" (on 19x19 and smaller) -> pass */
STATIC FUNCTION SgfPoint( cVal, nSize )

   LOCAL x, y

   cVal := Lower( AllTrim( cVal ) )
   IF Len( cVal ) != 2 .OR. ( cVal == "tt" .AND. nSize <= 19 )
      RETURN { 0, 0 }
   ENDIF
   x := Asc( Left( cVal, 1 ) ) - 96
   y := Asc( Right( cVal, 1 ) ) - 96

RETURN IIF( x >= 1 .AND. y >= 1 .AND. x <= nSize .AND. y <= nSize, { x, y }, { 0, 0 } )

FUNCTION GO_SGFLOAD( cFile, hProps )

   LOCAL a, h, m

   IF ! hb_FileExists( cFile ) .OR. ( a := GO_SGFREAD( hb_MemoRead( cFile ) ) ) == NIL
      RETURN NIL
   ENDIF
   IF a[ 1 ] < 5 .OR. a[ 1 ] > 19
      RETURN NIL
   ENDIF
   hProps := a[ 4 ]
   h := GO_NEW( a[ 1 ], a[ 2 ] )
   FOR EACH m IN a[ 3 ]
      IF ! GO_PLAY( h, m[ 1 ], m[ 2 ] )
         EXIT
      ENDIF
   NEXT

RETURN h

FUNCTION GO_SGFTEXT( hGame, hProps )

   LOCAL aInfo := GO_INFO( hGame ), a := GO_HISTORY( hGame ), c, i, k, v

   c := "(;GM[1]FF[4]CA[UTF-8]AP[hbgo]SZ[" + hb_ntos( aInfo[ 1 ] ) + "]KM[" + NumText( aInfo[ 2 ] ) + "]"
   IF HB_ISHASH( hProps )
      FOR EACH v IN hProps
         k := Upper( v:__enumKey() )
         IF !( "|" + k + "|" $ "|GM|FF|CA|AP|SZ|KM|" )
            c += k + "[" + StrTran( hb_CStr( v ), "]", "\]" ) + "]"
         ENDIF
      NEXT
   ENDIF
   c += hb_eol()
   FOR i := 1 TO Len( a )
      c += ";" + IIF( i % 2 == 1, "B", "W" ) + "[" + ;
           IIF( a[ i ][ 1 ] == 0, "", Chr( 96 + a[ i ][ 1 ] ) + Chr( 96 + a[ i ][ 2 ] ) ) + "]"
      IF i % 10 == 0
         c += hb_eol()
      ENDIF
   NEXT

RETURN c + ")" + hb_eol()

FUNCTION GO_SGFSAVE( hGame, cFile, hProps )
RETURN hb_MemoWrit( cFile, GO_SGFTEXT( hGame, hProps ) )

/* GO_GAMESAVE( hGame [, cDir, hProps ] ) -> the file name, "" when it could
   not be written: the game as a new SGF file in cDir ("games"), named by
   the date and time (20261201-153012.sgf). A program that saves every game
   so collects them to learn from (tools/gobook sgf, tools/gonet data). */
FUNCTION GO_GAMESAVE( hGame, cDir, hProps )

   LOCAL cBase, cFile, n := 1

   cDir := hb_defaultValue( cDir, "games" )
   IF ! Empty( cDir ) .AND. ! Right( cDir, 1 ) $ "/\"
      cDir += hb_ps()
   ENDIF
   IF ! Empty( cDir ) .AND. ! hb_DirExists( cDir )
      hb_DirBuild( cDir )
   ENDIF
   hProps := hb_defaultValue( hProps, { => } )
   IF ! "DT" $ hProps
      hProps[ "DT" ] := hb_DToC( Date(), "yyyy-mm-dd" )
   ENDIF
   cBase := cDir + DToS( Date() ) + "-" + StrTran( Time(), ":" )
   cFile := cBase + ".sgf"
   DO WHILE hb_FileExists( cFile )
      cFile := cBase + "-" + hb_ntos( ++n ) + ".sgf"
   ENDDO

RETURN IIF( hb_MemoWrit( cFile, GO_SGFTEXT( hGame, hProps ) ), cFile, "" )

/* the stones that belong to the other color in most playouts */
FUNCTION GO_DEADSTONES( hGame, nPlayouts )

   LOCAL aOwn := GO_OWNER( hGame, hb_defaultValue( nPlayouts, 1000 ) ), c := GO_BOARD( hGame ), i, s, cDead := ""

   FOR i := 1 TO Len( c )
      s := SubStr( c, i, 1 )
      cDead += IIF( ( s == "X" .AND. aOwn[ i ] < -0.4 ) .OR. ( s == "O" .AND. aOwn[ i ] > 0.4 ), "x", "." )
   NEXT

RETURN cDead

FUNCTION GO_RESULT( hGame, cDead )

   LOCAL n := GO_SCORE( hGame, IIF( cDead == NIL, GO_DEADSTONES( hGame ), cDead ) )

RETURN IIF( n > 0, "B+", "W+" ) + NumText( Abs( n ) )

/* 7.5, 3, -0.5: no trailing zeros */
STATIC FUNCTION NumText( n )

   LOCAL c := LTrim( Str( n, 20, 2 ) )

   DO WHILE "." $ c .AND. Right( c, 1 ) $ "0."
      c := Left( c, Len( c ) - 1 )
   ENDDO

RETURN c

FUNCTION GO_POINTNAME( nSize, nX, nY )
RETURN IIF( nX == 0, "pass", SubStr( LETTERS, nX, 1 ) + hb_ntos( nSize + 1 - nY ) )

FUNCTION GO_POINTPARSE( nSize, cName, nX, nY )

   LOCAL n

   cName := Upper( AllTrim( cName ) )
   IF cName == "PASS"
      nX := nY := 0
      RETURN .T.
   ENDIF
   nX := At( Left( cName, 1 ), LETTERS )
   n := Val( SubStr( cName, 2 ) )
   IF nX < 1 .OR. nX > nSize .OR. n < 1 .OR. n > nSize
      RETURN .F.
   ENDIF
   nY := nSize + 1 - n

RETURN .T.
