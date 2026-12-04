/*
 * gocore.c - hbgo, the game of Go for Harbour: the board with its rules
 * (captures, ko, suicide, positional superko for the moves of the game) and
 * a Monte Carlo tree search with RAVE (all moves as first) and 3x3 patterns
 * in the playouts - the method of the strong programs before neural
 * networks. No dependencies.
 *
 * Coordinates for Harbour: nX column 1..N from the left, nY row 1..N from
 * the top, 0, 0 = pass. Colors: 1 black, 2 white.
 *
 *   GO_NEW( nSize, nKomi )            -> hGame (5 .. 19)
 *   GO_PLAY( hGame, nX, nY )          -> lLegal (the player to move)
 *   GO_LEGAL( hGame, nX, nY )         -> lLegal
 *   GO_UNDO( hGame )                  -> lDone (takes the last move back)
 *   GO_INFO( hGame )                  -> { nSize, nKomi, nToMove, nMoves,
 *                                          nCapsByBlack, nCapsByWhite,
 *                                          nLastX, nLastY, nPasses }
 *   GO_BOARD( hGame )                 -> cBoard (N * N of ".", "X", "O", row by row)
 *   GO_HISTORY( hGame )               -> { { nX, nY }, ... }
 *   GO_KOMI( hGame [, nKomi ] )       -> nOldKomi
 *   GO_THINK( hGame, nMillis [, lNew ] ) -> { nPlayouts, nX, nY, nWinrate, nVisitsBest, nThreads }
 *        searches for the player to move; lNew (default .T.) starts a new
 *        search, .F. goes on with the tree (a UI thinks in steps). The
 *        tree follows the moves played (GO_PLAY), so a search with .F.
 *        after the opponent's move goes on with what was found while he
 *        thought (pondering). With GO_SETUP( "threads", n ) n trees grow in
 *        n threads (root parallelization); their root counts are summed.
 *   GO_OWNER( hGame, nPlayouts )      -> { n1, ..., nN*N } -1 (white) .. 1 (black)
 *   GO_SCORE( hGame, cDead )          -> nScore: area of black - white - komi,
 *        cDead: N * N, "x" = a dead stone (removed before counting)
 *   GO_SETUP( cOption [, xValue ] )   -> xOldValue; "patterns", "book" (.T.),
 *        "threads" (1; 0 = every processor, GO_SETUP( "cpus" ) tells how many)
 *   GO_BOOKADD( hGame, nWinner [, nMoves ] ) -> nCounted  (learn from a game)
 *   GO_BOOKMOVES( hGame )             -> { { nX, nY, nGames, nWins }, ... }
 *   GO_BOOKSAVE( cFile ), GO_BOOKLOAD( cFile ) -> lOk, GO_BOOKSIZE(), GO_BOOKCLEAR()
 *   GO_FEATURES( hGame [, nSym, lBytes ] ) -> the input planes of a network
 *   GO_NFEATURES(), GO_MOVEINDEX( nSize, nX, nY [, nSym ] ) -> 0 .. N*N
 *   GO_SETPOLICY( aPredictor | NIL [, nWeight, nDepth ] ), GO_POLICY( hGame ) -> aProbs
 *   GO_SEED( n )
 *
 * Copyright 2026 Srdjan Dragojlovic. License: the Harbour license (GPL 2 or
 * later with the Harbour exception), see LICENSE.txt
 */

#include "hbapi.h"
#include "hbapiitm.h"
#include "hbapierr.h"
#include "hbdate.h"
#include "hbapifs.h"

#include <string.h>
#include <math.h>

/* the threads of the search (gothread.c): every thread has its own random
   numbers, the only state the search changes besides its tree */
#if defined( _MSC_VER )
#  define GO_TLS  __declspec( thread )
#elif defined( __GNUC__ ) || defined( __clang__ )
#  define GO_TLS  __thread
#endif
#if defined( GO_TLS )
#  define GO_MAXTHREADS  64
#else
#  define GO_TLS
#  define GO_MAXTHREADS  1
#endif

extern int    go_cpuCount( void );
extern void * go_threadStart( void ( * fn )( void * ), void * arg );
extern void   go_threadJoin( void * h );
extern void   go_lock( void );
extern void   go_unlock( void );

#define GO_MAXN      19
#define GO_W         ( GO_MAXN + 2 )
#define GO_AREA      ( GO_W * GO_W )
#define GO_PASS      0
#define GO_MAXHIST   1024

#define EMPTY        0
#define BLACK        1
#define WHITE        2
#define BORDER       3

#define OPP( c )     ( 3 - ( c ) )

/* ------------------------------------------------------------ the board */

typedef struct
{
   int            n;
   unsigned char  c[ GO_AREA ];       /* the point's color */
   short          head[ GO_AREA ];    /* the group of a stone: its first stone */
   short          next[ GO_AREA ];    /* the stones of a group: a ring */
   short          size[ GO_AREA ];    /* by head */
   short          libs[ GO_AREA ];    /* pseudo liberties (each stone - empty point pair) */
   int            lsum[ GO_AREA ];    /* their sum and sum of squares: */
   int            lsum2[ GO_AREA ];   /*   one real liberty when libs * lsum2 == lsum ^ 2 */
   short          empty[ GO_AREA ];   /* the empty points, and where each one is in it */
   short          epos[ GO_AREA ];
   int            nEmpty;
   int            ko;                 /* the point forbidden by ko, 0 none */
   int            toMove;
   int            caps[ 3 ];          /* stones captured by black / white */
   int            last, last2;        /* the last two moves (0 pass, -1 none) */
   int            passes;             /* consecutive passes */
   HB_U64         hash;
} GOBOARD;

static int     s_dir[ 4 ];
static HB_U64  s_zob[ 3 ][ GO_AREA ];
static GO_TLS HB_U64 s_rnd = 0x9E3779B97F4A7C15ULL;
static int     s_init = 0;

static void pat3_init( void );

static HB_U64 go_rand64( void )
{
   /* xorshift64* */
   s_rnd ^= s_rnd >> 12;
   s_rnd ^= s_rnd << 25;
   s_rnd ^= s_rnd >> 27;
   return s_rnd * 0x2545F4914F6CDD1DULL;
}

static unsigned go_rand( unsigned n )
{
   return ( unsigned ) ( ( go_rand64() >> 33 ) % n );
}

static void go_init( void )
{
   if( ! s_init )
   {
      int i, k;
      HB_U64 save = s_rnd;

      s_rnd = 0x123456789ABCDEFULL;
      for( k = 0; k < 3; k++ )
         for( i = 0; i < GO_AREA; i++ )
            s_zob[ k ][ i ] = go_rand64();
      s_rnd = save;
      s_dir[ 0 ] = -GO_W;
      s_dir[ 1 ] = 1;
      s_dir[ 2 ] = GO_W;
      s_dir[ 3 ] = -1;
      pat3_init();
      s_init = 1;
   }
}

#define PT( b, x, y )   ( ( ( y ) + 1 ) * GO_W + ( x ) + 1 )   /* x, y 0-based */

static void board_clear( GOBOARD * b, int n )
{
   int x, y;

   memset( b, 0, sizeof( GOBOARD ) );
   b->n = n;
   for( x = 0; x < GO_AREA; x++ )
      b->c[ x ] = BORDER;
   b->nEmpty = 0;
   for( y = 0; y < n; y++ )
      for( x = 0; x < n; x++ )
      {
         int p = PT( b, x, y );
         b->c[ p ] = EMPTY;
         b->epos[ p ] = ( short ) b->nEmpty;
         b->empty[ b->nEmpty++ ] = ( short ) p;
      }
   b->toMove = BLACK;
   b->last = b->last2 = -1;
}

static void empty_remove( GOBOARD * b, int p )
{
   int i = b->epos[ p ], q = b->empty[ --b->nEmpty ];

   b->empty[ i ] = ( short ) q;
   b->epos[ q ] = ( short ) i;
}

static void empty_add( GOBOARD * b, int p )
{
   b->epos[ p ] = ( short ) b->nEmpty;
   b->empty[ b->nEmpty++ ] = ( short ) p;
}

static void lib_add( GOBOARD * b, int g, int p )
{
   b->libs[ g ]++;
   b->lsum[ g ] += p;
   b->lsum2[ g ] += p * p;
}

static void lib_del( GOBOARD * b, int g, int p )
{
   b->libs[ g ]--;
   b->lsum[ g ] -= p;
   b->lsum2[ g ] -= p * p;
}

/* the one liberty of a group in atari, else 0 */
static int group_atari( const GOBOARD * b, int g )
{
   int n = b->libs[ g ];

   if( n > 0 && n * b->lsum2[ g ] == b->lsum[ g ] * b->lsum[ g ] )
      return b->lsum[ g ] / n;
   return 0;
}

static void group_remove( GOBOARD * b, int g )
{
   int p = g, color = b->c[ g ], d;

   do
   {
      int q;

      b->c[ p ] = EMPTY;
      b->hash ^= s_zob[ color ][ p ];
      empty_add( b, p );
      for( d = 0; d < 4; d++ )
      {
         q = p + s_dir[ d ];
         if( b->c[ q ] == BLACK || b->c[ q ] == WHITE )
         {
            if( b->head[ q ] != g )
               lib_add( b, b->head[ q ], p );
         }
      }
      q = b->next[ p ];
      p = q;
   }
   while( p != g );
}

/* the stones of group g2 join group g1 */
static void group_merge( GOBOARD * b, int g1, int g2 )
{
   int p = g2, t;

   do
   {
      b->head[ p ] = ( short ) g1;
      p = b->next[ p ];
   }
   while( p != g2 );
   t = b->next[ g1 ];
   b->next[ g1 ] = b->next[ g2 ];
   b->next[ g2 ] = ( short ) t;
   b->size[ g1 ] += b->size[ g2 ];
   b->libs[ g1 ] += b->libs[ g2 ];
   b->lsum[ g1 ] += b->lsum[ g2 ];
   b->lsum2[ g1 ] += b->lsum2[ g2 ];
}

/* legal for color at p (empty, not ko, not suicide) */
static int board_legal( const GOBOARD * b, int p, int color )
{
   int d;

   if( p == GO_PASS )
      return 1;
   if( b->c[ p ] != EMPTY || p == b->ko )
      return 0;
   for( d = 0; d < 4; d++ )
   {
      int q = p + s_dir[ d ], c = b->c[ q ];

      if( c == EMPTY )
         return 1;
      if( c == color )
      {
         if( ! group_atari( b, b->head[ q ] ) )
            return 1;
      }
      else if( c == OPP( color ) )
      {
         if( group_atari( b, b->head[ q ] ) )
            return 1;
      }
   }
   return 0;
}

/* plays a legal move of the player to move */
static void board_play( GOBOARD * b, int p )
{
   int color = b->toMove, d, captured = 0, capPt = 0;

   b->ko = 0;
   b->last2 = b->last;
   b->last = p;
   b->toMove = OPP( color );
   if( p == GO_PASS )
   {
      b->passes++;
      return;
   }
   b->passes = 0;
   b->c[ p ] = ( unsigned char ) color;
   b->hash ^= s_zob[ color ][ p ];
   empty_remove( b, p );
   b->head[ p ] = ( short ) p;
   b->next[ p ] = ( short ) p;
   b->size[ p ] = 1;
   b->libs[ p ] = 0;
   b->lsum[ p ] = 0;
   b->lsum2[ p ] = 0;
   for( d = 0; d < 4; d++ )
   {
      int q = p + s_dir[ d ], c = b->c[ q ];

      if( c == EMPTY )
         lib_add( b, p, q );
      else if( c == BLACK || c == WHITE )
         lib_del( b, b->head[ q ], p );
   }
   for( d = 0; d < 4; d++ )
   {
      int q = p + s_dir[ d ], c = b->c[ q ];

      if( c == color )
      {
         int g = b->head[ q ], h = b->head[ p ];
         if( g != h )
         {
            if( b->size[ g ] >= b->size[ h ] )
               group_merge( b, g, h );
            else
               group_merge( b, h, g );
         }
      }
      else if( c == OPP( color ) )
      {
         int g = b->head[ q ];
         if( b->libs[ g ] == 0 )
         {
            captured += b->size[ g ];
            capPt = g;
            group_remove( b, g );
         }
      }
   }
   b->caps[ color ] += captured;
   if( captured == 1 )
   {
      int h = b->head[ p ];
      if( b->size[ h ] == 1 && group_atari( b, h ) == capPt )
         b->ko = capPt;
   }
}

/* an eye of color: the neighbors own stones (or the edge), at most one
   diagonal of the opponent (none at the edge) */
static int board_eye( const GOBOARD * b, int p, int color )
{
   static const int diag[ 4 ] = { -GO_W - 1, -GO_W + 1, GO_W - 1, GO_W + 1 };
   int d, bad = 0, edge = 0;

   for( d = 0; d < 4; d++ )
   {
      int c = b->c[ p + s_dir[ d ] ];
      if( c != color && c != BORDER )
         return 0;
   }
   for( d = 0; d < 4; d++ )
   {
      int c = b->c[ p + diag[ d ] ];
      if( c == BORDER )
         edge = 1;
      else if( c == OPP( color ) )
         bad++;
   }
   return bad + edge < 2;
}

/* the liberties the stone at p (empty) would have, at most 2 counted: a
   self-atari check (captures counted as liberties) */
static int board_libs_after( const GOBOARD * b, int p, int color )
{
   int libs[ 8 ], n = 0, d, i;

   for( d = 0; d < 4; d++ )
   {
      int q = p + s_dir[ d ], c = b->c[ q ];

      if( c == EMPTY )
      {
         for( i = 0; i < n && libs[ i ] != q; i++ ) {}
         if( i == n )
         {
            libs[ n++ ] = q;
            if( n >= 2 )
               return 2;
         }
      }
      else if( c == OPP( color ) )
      {
         if( group_atari( b, b->head[ q ] ) )
            return 2;                 /* captures: enough */
      }
   }
   for( d = 0; d < 4; d++ )
   {
      int q = p + s_dir[ d ];

      if( b->c[ q ] == color )
      {
         int g = b->head[ q ], s = g, e;
         do
         {
            for( e = 0; e < 4; e++ )
            {
               int r = s + s_dir[ e ];
               if( b->c[ r ] == EMPTY && r != p )
               {
                  for( i = 0; i < n && libs[ i ] != r; i++ ) {}
                  if( i == n )
                  {
                     libs[ n++ ] = r;
                     if( n >= 2 )
                        return 2;
                  }
               }
            }
            s = b->next[ s ];
         }
         while( s != g );
      }
   }
   return n;
}

/* the group size p would join (the stone itself counted) */
static int board_join_size( const GOBOARD * b, int p, int color )
{
   int d, n = 1, seen[ 4 ], k = 0, i;

   for( d = 0; d < 4; d++ )
   {
      int q = p + s_dir[ d ];
      if( b->c[ q ] == color )
      {
         int g = b->head[ q ];
         for( i = 0; i < k && seen[ i ] != g; i++ ) {}
         if( i == k )
         {
            seen[ k++ ] = g;
            n += b->size[ g ];
         }
      }
   }
   return n;
}

/* area score (Tromp-Taylor on a settled board): black - white */
static int board_area( const GOBOARD * b )
{
   int x, y, s = 0;

   for( y = 0; y < b->n; y++ )
      for( x = 0; x < b->n; x++ )
      {
         int p = PT( b, x, y ), c = b->c[ p ];
         if( c == BLACK )
            s++;
         else if( c == WHITE )
            s--;
         else
         {
            int d, nb = 0, nw = 0;
            for( d = 0; d < 4; d++ )
            {
               int k = b->c[ p + s_dir[ d ] ];
               if( k == BLACK ) nb++;
               else if( k == WHITE ) nw++;
            }
            if( nb && ! nw ) s++;
            else if( nw && ! nb ) s--;
         }
      }
   return s;
}

/* ------------------------------------------------------------ 3x3 patterns

   The shapes around an empty point that are good moves in most positions
   (the patterns of MoGo, as written in Michi by Petr Baudis): X, O stones
   (both colors: every pattern also with the colors swapped), "." empty,
   " " off the board, "?" anything, "x" not X, "o" not O. The point is the
   center. All rotations and mirrors are put in a table of 65536 entries,
   indexed by the 8 neighbors (2 bits each). */

static unsigned char s_pat3[ 65536 ];
static int s_usePat = 1;
static const int s_n8[ 8 ] = { -GO_W - 1, -GO_W, -GO_W + 1, -1, 1, GO_W - 1, GO_W, GO_W + 1 };

static const char * const s_pat3src[] = {
   "XOX" "..." "???",      /* hane: enclosing */
   "XO." "..." "?.?",      /* hane: non-cutting */
   "XO?" "X.." "x.?",      /* hane: magari */
   ".O." "X.." "...",      /* katatsuke, diagonal attachment */
   "XO?" "O.o" "?o?",      /* cut: unprotected */
   "XO?" "O.X" "???",      /* cut: peeped */
   "?X?" "O.O" "ooo",      /* cut: de */
   "OX?" "o.O" "???",      /* cut: keima */
   "X.?" "O.?" "   ",      /* side: chase */
   "OX?" "X.O" "   ",      /* side: block side cut */
   "?X?" "x.O" "   ",      /* side: block side connection */
   "?XO" "x.x" "   ",      /* side: sagari */
   "?OX" "X.O" "   ",      /* side: cut */
   NULL };

static void pat3_expand( char * p, int i )
{
   static const int idx[ 8 ] = { 0, 1, 2, 3, 5, 6, 7, 8 };
   int k, code = 0;

   for( ; i < 9; i++ )
   {
      const char * alt = p[ i ] == '?' ? ".XO " : p[ i ] == 'x' ? ".O " : p[ i ] == 'o' ? ".X " : NULL;

      if( alt )
      {
         char save = p[ i ];
         for( ; *alt; alt++ )
         {
            p[ i ] = *alt;
            pat3_expand( p, i + 1 );
         }
         p[ i ] = save;
         return;
      }
   }
   for( k = 0; k < 8; k++ )
   {
      char c = p[ idx[ k ] ];
      code |= ( c == '.' ? EMPTY : c == 'X' ? BLACK : c == 'O' ? WHITE : BORDER ) << ( k * 2 );
   }
   s_pat3[ code ] = 1;
}

static void pat3_init( void )
{
   int i, w, f, r, k, c, y;
   char p[ 9 ], q[ 9 ];

   for( i = 0; s_pat3src[ i ]; i++ )
      for( w = 0; w < 2; w++ )
         for( f = 0; f < 2; f++ )
            for( r = 0; r < 4; r++ )
            {
               memcpy( p, s_pat3src[ i ], 9 );
               if( w )
                  for( k = 0; k < 9; k++ )
                     p[ k ] = p[ k ] == 'X' ? 'O' : p[ k ] == 'O' ? 'X' :
                              p[ k ] == 'x' ? 'o' : p[ k ] == 'o' ? 'x' : p[ k ];
               if( f )
               {
                  for( y = 0; y < 3; y++ )
                     for( c = 0; c < 3; c++ )
                        q[ y * 3 + c ] = p[ y * 3 + 2 - c ];
                  memcpy( p, q, 9 );
               }
               for( k = 0; k < r; k++ )
               {
                  for( y = 0; y < 3; y++ )
                     for( c = 0; c < 3; c++ )
                        q[ y * 3 + c ] = p[ ( 2 - c ) * 3 + y ];
                  memcpy( p, q, 9 );
               }
               pat3_expand( p, 0 );
            }
}

static int pat3_code( const GOBOARD * b, int p )
{
   int k, code = 0;

   for( k = 0; k < 8; k++ )
      code |= b->c[ p + s_n8[ k ] ] << ( k * 2 );
   return code;
}

#define PAT3_MATCH( b, p )   ( s_pat3[ pat3_code( b, p ) ] )

/* ------------------------------------------------------------ playouts */

/* a move that answers the last one: captures a group put in atari next to
   it, saves an own group the last move put in atari; 0: none */
static int playout_tactics( const GOBOARD * b )
{
   int color = b->toMove, last = b->last, d, cand[ 16 ], n = 0;

   if( last <= 0 )
      return 0;
   for( d = 0; d < 4; d++ )
   {
      int q = last + s_dir[ d ], c = b->c[ q ], lib;

      if( c == color )
      {
         /* own group in atari: run (when it gets more liberties) */
         lib = group_atari( b, b->head[ q ] );
         if( lib && n < 16 && board_legal( b, lib, color ) && board_libs_after( b, lib, color ) >= 2 )
            cand[ n++ ] = lib;
         /* ... or capture an adjacent attacker in atari */
         if( lib )
         {
            int g = b->head[ q ], s = g;
            do
            {
               int e;
               for( e = 0; e < 4 && n < 16; e++ )
               {
                  int r = s + s_dir[ e ];
                  if( b->c[ r ] == OPP( color ) )
                  {
                     int l2 = group_atari( b, b->head[ r ] );
                     if( l2 && board_legal( b, l2, color ) )
                        cand[ n++ ] = l2;
                  }
               }
               s = b->next[ s ];
            }
            while( s != g && n < 16 );
         }
      }
   }
   /* the last stone's group itself in atari: capture it */
   if( b->c[ last ] == OPP( color ) && n < 16 )
   {
      int lib = group_atari( b, b->head[ last ] );
      if( lib && board_legal( b, lib, color ) )
         cand[ n++ ] = lib;
   }
   return n ? cand[ go_rand( ( unsigned ) n ) ] : 0;
}

/* a good shape next to the last move (3x3 patterns), not a self-atari;
   0: none */
static int playout_pattern( const GOBOARD * b )
{
   int color = b->toMove, last = b->last, k, cand[ 8 ], n = 0;

   if( last <= 0 )
      return 0;
   for( k = 0; k < 8; k++ )
   {
      int q = last + s_n8[ k ];

      if( b->c[ q ] == EMPTY && PAT3_MATCH( b, q ) && board_legal( b, q, color ) &&
          board_libs_after( b, q, color ) >= 2 )
         cand[ n++ ] = q;
   }
   return n ? cand[ go_rand( ( unsigned ) n ) ] : 0;
}

/* a random move: legal, not into an own eye, not a self-atari of more than
   one stone; 0 = pass (no such move) */
static int playout_random( const GOBOARD * b )
{
   int color = b->toMove, n = b->nEmpty, i, start;

   if( n == 0 )
      return GO_PASS;
   start = ( int ) go_rand( ( unsigned ) n );
   for( i = 0; i < n; i++ )
   {
      int p = b->empty[ ( start + i ) % n ];

      if( board_eye( b, p, color ) || ! board_legal( b, p, color ) )
         continue;
      if( board_libs_after( b, p, color ) < 2 && board_join_size( b, p, color ) > 1 )
         continue;
      return p;
   }
   return GO_PASS;
}

/* plays b to the end; amaf[ p ]: the color that played p first (0 none);
   returns the area score black - white */
static int playout( GOBOARD * b, unsigned char * amaf )
{
   int limit = b->n * b->n * 3, moves = 0;

   while( b->passes < 2 && moves++ < limit )
   {
      int p = playout_tactics( b );

      if( ! p && s_usePat )
         p = playout_pattern( b );
      if( ! p )
         p = playout_random( b );
      if( p && amaf && ! amaf[ p ] )
         amaf[ p ] = ( unsigned char ) b->toMove;
      board_play( b, p );
   }
   return board_area( b );
}

/* ------------------------------------------------------------ the book

   What the engine learned from finished games (its own, yours, games of
   masters from SGF files), kept between games in a file: for a position of
   the opening and a move played there, how many games went on from it and
   how many of them the player of the move won. A position is stored in one
   of its 8 symmetric forms (rotations, mirrors: the one with the smallest
   hash), so a lesson from one corner holds in all four. In the search the
   counts are a prior of the moves: a move that lost often is tried less. */

typedef struct
{
   HB_U64   key;              /* the position (canonical) and the move */
   float    games, wins;
} GOBOOKE;

static GOBOOKE * s_book = NULL;
static HB_SIZE   s_bookCap = 0, s_bookCnt = 0;
static int       s_useBook = 1;

#define BOOK_MAXSTONES  40    /* deeper positions repeat too seldom */
#define BOOK_PRIOR      4.0f  /* one game counts as so many playouts */

/* point p under symmetry s (bit 0: mirror x, 1: mirror y, 2: swap x and y) */
static int sym_point( int n, int p, int s )
{
   int x, y, t;

   if( p == GO_PASS )
      return GO_PASS;
   x = p % GO_W - 1;
   y = p / GO_W - 1;
   if( s & 1 )
      x = n - 1 - x;
   if( s & 2 )
      y = n - 1 - y;
   if( s & 4 )
   {
      t = x;
      x = y;
      y = t;
   }
   return ( y + 1 ) * GO_W + x + 1;
}

static HB_U64 book_poshash( const GOBOARD * b, int s )
{
   HB_U64 h = 0x51ED270B27D3C9A5ULL * ( HB_U64 ) ( b->n * 4 + b->toMove );
   int x, y;

   for( y = 0; y < b->n; y++ )
      for( x = 0; x < b->n; x++ )
      {
         int p = PT( b, x, y ), c = b->c[ p ];
         if( c == BLACK || c == WHITE )
            h ^= s_zob[ c ][ sym_point( b->n, p, s ) ];
      }
   return h;
}

/* the canonical hash of the position; syms: the symmetries that give it */
static HB_U64 book_canon( const GOBOARD * b, int * syms, int * nSyms )
{
   HB_U64 h[ 8 ], hMin;
   int s, n = 0;

   for( s = 0; s < 8; s++ )
      h[ s ] = book_poshash( b, s );
   hMin = h[ 0 ];
   for( s = 1; s < 8; s++ )
      if( h[ s ] < hMin )
         hMin = h[ s ];
   for( s = 0; s < 8; s++ )
      if( h[ s ] == hMin )
         syms[ n++ ] = s;
   *nSyms = n;
   return hMin;
}

static HB_U64 book_key( HB_U64 pos, int move )
{
   HB_U64 k = pos ^ ( ( HB_U64 ) ( move + 1 ) * 0xD6E8FEB86659FD93ULL );

   return k ? k : 1;
}

static void book_grow( void );

static GOBOOKE * book_find( HB_U64 key, int add )
{
   HB_SIZE i;

   if( add && ( s_bookCnt + 1 ) * 2 > s_bookCap )
      book_grow();
   if( ! s_bookCap )
      return NULL;
   i = ( HB_SIZE ) ( key ^ ( key >> 29 ) ) & ( s_bookCap - 1 );
   while( s_book[ i ].key )
   {
      if( s_book[ i ].key == key )
         return &s_book[ i ];
      i = ( i + 1 ) & ( s_bookCap - 1 );
   }
   if( ! add )
      return NULL;
   s_book[ i ].key = key;
   s_book[ i ].games = s_book[ i ].wins = 0;
   s_bookCnt++;
   return &s_book[ i ];
}

static void book_grow( void )
{
   GOBOOKE * old = s_book;
   HB_SIZE oldCap = s_bookCap, i;

   s_bookCap = oldCap ? oldCap * 2 : ( 1 << 14 );
   s_book = ( GOBOOKE * ) hb_xgrabz( sizeof( GOBOOKE ) * s_bookCap );
   s_bookCnt = 0;
   for( i = 0; i < oldCap; i++ )
      if( old[ i ].key )
      {
         GOBOOKE * e = book_find( old[ i ].key, 1 );
         e->games = old[ i ].games;
         e->wins = old[ i ].wins;
      }
   if( old )
      hb_xfree( old );
}

/* counts the move p of the position b (all its canonical forms) */
static void book_count( const GOBOARD * b, int p, float games, float wins )
{
   int syms[ 8 ], nSyms, i, k, done[ 8 ], nDone = 0;
   HB_U64 pos = book_canon( b, syms, &nSyms );

   for( i = 0; i < nSyms; i++ )
   {
      int m = sym_point( b->n, p, syms[ i ] );
      GOBOOKE * e;

      for( k = 0; k < nDone && done[ k ] != m; k++ ) {}
      if( k < nDone )
         continue;
      done[ nDone++ ] = m;
      e = book_find( book_key( pos, m ), 1 );
      e->games += games;
      e->wins += wins;
   }
}

static int board_stones( const GOBOARD * b )
{
   return b->n * b->n - b->nEmpty;
}

/* ------------------------------------------------------------ features

   The position as input planes for a neural network, from the side of the
   player to move, each plane N x N row by row (the points in symmetry s):
     0 own stones          1 the opponent's stones   2 empty
     3 own groups with one liberty      4 the opponent's with one
     5 own groups with two liberties    6 the opponent's with two
     7 the last move       8 legal moves (not into an own eye)
     9 ones (the board) */

#define GO_NFEAT   10

/* the real liberties of a group, counted up to 3 */
static int group_libs3( const GOBOARD * b, int g )
{
   int libs[ 3 ], n = 0, s = g, d, i;

   do
   {
      for( d = 0; d < 4; d++ )
      {
         int q = s + s_dir[ d ];
         if( b->c[ q ] == EMPTY )
         {
            for( i = 0; i < n && libs[ i ] != q; i++ ) {}
            if( i == n )
            {
               libs[ n++ ] = q;
               if( n == 3 )
                  return 3;
            }
         }
      }
      s = b->next[ s ];
   }
   while( s != g );
   return n;
}

static int sym_index( int n, int p, int s )
{
   int q = sym_point( n, p, s );

   return ( q / GO_W - 1 ) * n + ( q % GO_W - 1 );
}

/* f: GO_NFEAT * n * n, filled here */
static void go_features( const GOBOARD * b, int s, float * f )
{
   int n = b->n, nn = n * n, x, y, color = b->toMove, opp = OPP( color );
   unsigned char libs[ GO_AREA ];

   memset( f, 0, sizeof( float ) * GO_NFEAT * nn );
   memset( libs, 0, sizeof( libs ) );
   for( y = 0; y < n; y++ )
      for( x = 0; x < n; x++ )
      {
         int p = PT( b, x, y ), c = b->c[ p ], k = sym_index( n, p, s );

         f[ 9 * nn + k ] = 1;
         if( c == EMPTY )
         {
            f[ 2 * nn + k ] = 1;
            if( board_legal( b, p, color ) && ! board_eye( b, p, color ) )
               f[ 8 * nn + k ] = 1;
         }
         else
         {
            int h = b->head[ p ], own = c == color, l;
            f[ ( own ? 0 : 1 ) * nn + k ] = 1;
            if( ! libs[ h ] )
               libs[ h ] = ( unsigned char ) group_libs3( b, h );
            l = libs[ h ];
            if( l == 1 )
               f[ ( own ? 3 : 4 ) * nn + k ] = 1;
            else if( l == 2 )
               f[ ( own ? 5 : 6 ) * nn + k ] = 1;
         }
      }
   if( b->last > 0 )
      f[ 7 * nn + sym_index( n, b->last, s ) ] = 1;
   HB_SYMBOL_UNUSED( opp );
}

/* ------------------------------------------------------------ the policy

   A neural network (or anything) that gives each move a probability: a C
   function, set by GO_SETPOLICY() from an array { pFunc, pCtx, xKeep, nIn,
   nOut } (hbnn: NN_PREDICTOR( hModel )). The search uses the probabilities
   as a prior of the moves of every new node. */

typedef int ( * GO_PREDFUNC )( void * pCtx, const float * x, int nRows, float * out );

static GO_PREDFUNC s_polFunc = NULL;
static void *      s_polCtx = NULL;
static PHB_ITEM    s_polKeep = NULL;
static int         s_polIn = 0, s_polOut = 0;
static float       s_polEq = 40.0f;
static int         s_polDepth = 2;
static int         s_threads = 1;

/* the probabilities of the moves of b (index y * n + x, pass n * n) in
   out; 0 when there is no policy for this board */
static int policy_eval( const GOBOARD * b, float * out )
{
   float f[ GO_NFEAT * GO_MAXN * GO_MAXN ];
   int n = b->n;

   if( ! s_polFunc || s_polIn != GO_NFEAT * n * n || s_polOut != n * n + 1 )
      return 0;
   go_features( b, 0, f );
   /* the network keeps its buffers in the model: one thread at a time. The
      first call (it may reserve them) is the root's, in the main thread */
   if( s_threads > 1 )
   {
      int ok;
      go_lock();
      ok = s_polFunc( s_polCtx, f, 1, out ) == s_polOut;
      go_unlock();
      return ok;
   }
   return s_polFunc( s_polCtx, f, 1, out ) == s_polOut;
}

/* ------------------------------------------------------------ the tree */

typedef struct
{
   int      first;          /* children: index of the first, -1 not expanded */
   short    nChild;
   short    move;
   int      real;           /* simulations through the node (the priors not counted) */
   float    visits, wins;   /* wins of the player who played move */
   float    rvisits, rwins; /* RAVE (AMAF) */
} GONODE;

#define GO_MAXNODES  ( 1 << 21 )
#define RAVE_EQUIV   3500.0f
#define EXPAND_AT    8
#define PRIOR_N      10.0f

typedef struct _GOGAME
{
   GOBOARD     board;               /* the game's position */
   int         hist[ GO_MAXHIST ];  /* the moves of the game */
   HB_U64      hhash[ GO_MAXHIST + 1 ];
   int         nHist;
   double      komi;
   GONODE *    nodes;
   int         nNodes;
   int         root;
   long        playouts;
   struct _GOGAME * aux[ GO_MAXTHREADS ];  /* the trees of the other threads */
} GOGAME;

static int tree_new_node( GOGAME * g, int move )
{
   GONODE * n;

   if( g->nNodes >= GO_MAXNODES )
      return -1;
   n = &g->nodes[ g->nNodes ];
   n->first = -1;
   n->nChild = 0;
   n->move = ( short ) move;
   n->real = 0;
   n->visits = n->wins = n->rvisits = n->rwins = 0;
   return g->nNodes++;
}

/* the moves of the root that repeat an earlier position of the game */
static int game_superko( const GOGAME * g, const GOBOARD * b, int p )
{
   GOBOARD t;
   int i;

   if( p == GO_PASS )
      return 0;
   t = *b;
   board_play( &t, p );
   for( i = 0; i <= g->nHist; i++ )
      if( g->hhash[ i ] == t.hash )
         return 1;
   return 0;
}

/* children of a node: the legal moves (no own eyes) and pass, with priors */
static void tree_expand( GOGAME * g, int ni, const GOBOARD * b, int isRoot, int depth )
{
   int color = b->toMove, i, k, first = -1, cnt = 0;

   HB_U64 bookPos = 0;
   int bookSym = 0, havePol;
   float pol[ GO_MAXN * GO_MAXN + 1 ], polMax = 0;

   if( g->nNodes + b->nEmpty + 1 > GO_MAXNODES )
      return;                    /* the tree is full: the leaf stays a leaf */
   if( s_useBook && s_bookCnt > 0 && board_stones( b ) < BOOK_MAXSTONES )
   {
      int syms[ 8 ], nSyms;
      bookPos = book_canon( b, syms, &nSyms );
      bookSym = syms[ 0 ];
   }
   /* the network near the root only: deeper, a call costs more playouts
      than its advice is worth */
   havePol = depth <= s_polDepth && policy_eval( b, pol );
   if( havePol )
      for( i = 0; i <= b->n * b->n; i++ )
         if( pol[ i ] > polMax )
            polMax = pol[ i ];
   for( i = 0; i <= b->nEmpty; i++ )
   {
      int p = i < b->nEmpty ? b->empty[ i ] : GO_PASS;
      float pw = 0.5f, pn = PRIOR_N;

      if( p != GO_PASS )
      {
         int libs;
         if( ! board_legal( b, p, color ) || board_eye( b, p, color ) )
            continue;
         if( isRoot && game_superko( g, b, p ) )
            continue;
         libs = board_libs_after( b, p, color );
         if( libs < 2 )
         {
            /* self-atari: bad, unless it captures (counted as 2 above) */
            pw = 0.1f;
            pn = 20.0f;
         }
         else
         {
            int d, cap = 0, near = 0;
            for( d = 0; d < 4; d++ )
            {
               int q = p + s_dir[ d ];
               if( b->c[ q ] == OPP( color ) && group_atari( b, b->head[ q ] ) )
                  cap = 1;
               if( b->c[ q ] == color && group_atari( b, b->head[ q ] ) )
                  near = 1;          /* saving an own group */
            }
            if( cap )
            {
               pw = 0.9f;
               pn = 30.0f;
            }
            else if( near )
            {
               pw = 0.75f;
               pn = 20.0f;
            }
            else if( s_usePat && PAT3_MATCH( b, p ) )
            {
               pw = 0.7f;
               pn = 20.0f;
            }
            else
            {
               /* the distance from the edge: the first line early in the game is bad */
               int x = p % GO_W - 1, y = p / GO_W - 1, e = b->n - 1;
               int dist = x < y ? x : y;
               if( e - x < dist ) dist = e - x;
               if( e - y < dist ) dist = e - y;
               if( dist == 0 && b->nEmpty > b->n * b->n / 2 )
               {
                  pw = 0.2f;
                  pn = 20.0f;
               }
               /* the opening: the second line is low, the third and the
                  fourth are where the stones go */
               else if( dist == 1 && b->nEmpty > b->n * b->n * 3 / 4 )
               {
                  pw = 0.35f;
                  pn = 20.0f;
               }
               else if( ( dist == 2 || dist == 3 ) && b->nEmpty > b->n * b->n * 3 / 4 )
               {
                  pw = 0.6f;
                  pn = 15.0f;
               }
               else if( b->last > 0 )
               {
                  /* near the last move */
                  int lx = b->last % GO_W - 1, ly = b->last / GO_W - 1;
                  int dx = lx - x, dy = ly - y;
                  if( dx * dx + dy * dy <= 5 )
                     pw = 0.6f;
               }
            }
         }
      }
      else
      {
         /* pass: only when there is little left to play */
         pw = b->nEmpty > b->n * b->n / 4 ? 0.0f : 0.3f;
         pn = 20.0f;
      }
      k = tree_new_node( g, p );
      if( k < 0 )
         break;
      if( first < 0 )
         first = k;
      g->nodes[ k ].visits = pn;
      g->nodes[ k ].wins = pw * pn;
      if( havePol && polMax > 0 )
      {
         /* the network's choice: the best move as 9 wins of 10, the moves
            it does not believe in as 3 of 10 */
         int idx = p == GO_PASS ? b->n * b->n : ( p / GO_W - 1 ) * b->n + ( p % GO_W - 1 );
         float r = ( float ) sqrt( pol[ idx ] / polMax );
         g->nodes[ k ].visits += s_polEq;
         g->nodes[ k ].wins += s_polEq * ( 0.3f + 0.6f * r );
      }
      if( bookPos )
      {
         GOBOOKE * e = book_find( book_key( bookPos, sym_point( b->n, p, bookSym ) ), 0 );
         if( e )
         {
            g->nodes[ k ].visits += e->games * BOOK_PRIOR;
            g->nodes[ k ].wins += e->wins * BOOK_PRIOR;
         }
      }
      cnt++;
   }
   if( cnt > 0 )
   {
      g->nodes[ ni ].first = first;
      g->nodes[ ni ].nChild = ( short ) cnt;
   }
}

/* the child to follow: RAVE blended with the node's own result */
static int tree_select( const GOGAME * g, int ni )
{
   const GONODE * n = &g->nodes[ ni ];
   int i, best = -1;
   float bestV = -1e9f;

   for( i = 0; i < n->nChild; i++ )
   {
      const GONODE * c = &g->nodes[ n->first + i ];
      float v, beta, w = c->visits > 0 ? c->wins / c->visits : 0.5f;
      float rw = c->rvisits > 0 ? c->rwins / c->rvisits : 0.5f;

      beta = c->rvisits / ( c->rvisits + c->visits + c->visits * c->rvisits / RAVE_EQUIV );
      v = ( 1.0f - beta ) * w + beta * rw;
      if( c->rvisits <= 0 )
         v = w;
      v += 0.001f * ( float ) go_rand( 100 ) / 100.0f;   /* ties at random */
      if( v > bestV )
      {
         bestV = v;
         best = n->first + i;
      }
   }
   return best;
}

/* one simulation: down the tree, expand, playout, results back up */
static void tree_simulate( GOGAME * g )
{
   GOBOARD b = g->board;
   int path[ GO_MAXN * GO_MAXN * 3 + 8 ], np = 0, ni = g->root, i, score;
   unsigned char amaf[ GO_AREA ];
   double s;
   int winner;

   memset( amaf, 0, sizeof( amaf ) );
   path[ np++ ] = ni;
   while( g->nodes[ ni ].first >= 0 && b.passes < 2 )
   {
      ni = tree_select( g, ni );
      if( ni < 0 )
         break;
      if( g->nodes[ ni ].move != GO_PASS && ! amaf[ g->nodes[ ni ].move ] )
         amaf[ g->nodes[ ni ].move ] = ( unsigned char ) b.toMove;
      board_play( &b, g->nodes[ ni ].move );
      path[ np++ ] = ni;
      if( np >= ( int ) ( sizeof( path ) / sizeof( path[ 0 ] ) ) - 1 )
         break;
   }
   if( ni >= 0 && g->nodes[ ni ].first < 0 && g->nodes[ ni ].real >= EXPAND_AT && b.passes < 2 )
      tree_expand( g, ni, &b, 0, np - 1 );
   if( b.passes >= 2 )
      b.passes = 0;              /* both passed in the tree: settle it by a playout */
   score = playout( &b, amaf );
   s = score - g->komi;
   winner = s > 0 ? BLACK : WHITE;
   g->playouts++;

   /* the player who played the move of a node: the opposite of the one to
      move at its parent; the root's player to move is g->board.toMove */
   {
      int toMove = g->board.toMove;
      for( i = 0; i < np; i++ )
      {
         GONODE * n = &g->nodes[ path[ i ] ];
         int played = i == 0 ? OPP( toMove ) : ( ( i % 2 ) == 1 ? toMove : OPP( toMove ) );
         int k;

         n->visits += 1.0f;
         n->real++;
         if( winner == played )
            n->wins += 1.0f;
         /* RAVE: the children whose move the player to move here played
            later in this simulation */
         if( n->first >= 0 )
         {
            int mover = OPP( played );
            for( k = 0; k < n->nChild; k++ )
            {
               GONODE * c = &g->nodes[ n->first + k ];
               if( c->move != GO_PASS && amaf[ c->move ] == mover )
               {
                  c->rvisits += 1.0f;
                  if( winner == mover )
                     c->rwins += 1.0f;
               }
            }
         }
      }
   }
}

/* ------------------------------------------------------------ the game */

static GOGAME * game_new( int n, double komi )
{
   GOGAME * g = ( GOGAME * ) hb_xgrabz( sizeof( GOGAME ) );

   go_init();
   board_clear( &g->board, n );
   g->komi = komi;
   g->hhash[ 0 ] = g->board.hash;
   g->nodes = NULL;
   g->root = -1;
   return g;
}

static void game_free( GOGAME * g )
{
   int i;

   for( i = 0; i < GO_MAXTHREADS; i++ )
      if( g->aux[ i ] )
         game_free( g->aux[ i ] );
   if( g->nodes )
      hb_xfree( g->nodes );
   hb_xfree( g );
}

static void game_tree_reset( GOGAME * g )
{
   if( ! g->nodes )
      g->nodes = ( GONODE * ) hb_xgrab( sizeof( GONODE ) * GO_MAXNODES );
   g->nNodes = 0;
   g->playouts = 0;
   g->root = tree_new_node( g, GO_PASS );
   tree_expand( g, g->root, &g->board, 1, 0 );
}

/* only the subtree of node ni stays, at the start of a new array (the
   tree has room again): breadth first, the children of a node together.
   A copied node keeps the old index of its first child until its turn. */
static int tree_compact( GOGAME * g, int ni )
{
   GONODE * nn = ( GONODE * ) hb_xgrab( sizeof( GONODE ) * GO_MAXNODES );
   int k, cnt = 1;

   nn[ 0 ] = g->nodes[ ni ];
   for( k = 0; k < cnt; k++ )
      if( nn[ k ].first >= 0 )
      {
         memcpy( &nn[ cnt ], &g->nodes[ nn[ k ].first ], sizeof( GONODE ) * nn[ k ].nChild );
         nn[ k ].first = cnt;
         cnt += nn[ k ].nChild;
      }
   hb_xfree( g->nodes );
   g->nodes = nn;
   g->nNodes = cnt;
   return 0;
}

/* a move played: the tree follows it, the node of the move becomes the
   root (what was searched under it stays: pondering), else a new tree at
   the next search. A tree half full keeps only that subtree. */
static void game_advance( GOGAME * g, int p )
{
   int newRoot = -1, i;

   if( g->root >= 0 && g->nodes )
   {
      const GONODE * r = &g->nodes[ g->root ];
      for( i = 0; i < r->nChild; i++ )
         if( g->nodes[ r->first + i ].move == p )
         {
            if( g->nodes[ r->first + i ].first >= 0 )
               newRoot = r->first + i;
            break;
         }
   }
   board_play( &g->board, p );
   g->hist[ g->nHist++ ] = p;
   g->hhash[ g->nHist ] = g->board.hash;
   if( newRoot >= 0 && g->nNodes > GO_MAXNODES / 2 )
      newRoot = tree_compact( g, newRoot );
   g->root = newRoot;
   if( newRoot >= 0 )
      g->playouts = g->nodes[ newRoot ].real;
}

static int game_play( GOGAME * g, int p )
{
   int i;

   if( g->nHist >= GO_MAXHIST - 1 || ! board_legal( &g->board, p, g->board.toMove ) )
      return 0;
   if( game_superko( g, &g->board, p ) )
      return 0;
   game_advance( g, p );
   for( i = 0; i < GO_MAXTHREADS; i++ )
      if( g->aux[ i ] && g->aux[ i ]->root >= 0 )
         game_advance( g->aux[ i ], p );
   return 1;
}

/* the trees of the other threads start from the game's position */
static void game_copy_state( GOGAME * a, const GOGAME * g )
{
   a->board = g->board;
   memcpy( a->hist, g->hist, sizeof( int ) * g->nHist );
   memcpy( a->hhash, g->hhash, sizeof( HB_U64 ) * ( g->nHist + 1 ) );
   a->nHist = g->nHist;
   a->komi = g->komi;
}

static void game_replay( GOGAME * g, int nMoves )
{
   int hist[ GO_MAXHIST ], i, n = nMoves;

   g->root = -1;                 /* every tree starts again */
   for( i = 0; i < GO_MAXTHREADS; i++ )
      if( g->aux[ i ] )
         g->aux[ i ]->root = -1;
   memcpy( hist, g->hist, sizeof( int ) * n );
   board_clear( &g->board, g->board.n );
   g->nHist = 0;
   g->hhash[ 0 ] = g->board.hash;
   for( i = 0; i < n; i++ )
      game_play( g, hist[ i ] );
}

/* ------------------------------------------------------------ Harbour */

static HB_GARBAGE_FUNC( go_release )
{
   GOGAME ** pg = ( GOGAME ** ) Cargo;

   if( *pg )
   {
      game_free( *pg );
      *pg = NULL;
   }
}

static const HB_GC_FUNCS s_gcGoFuncs = { go_release, hb_gcDummyMark };

static GOGAME * go_param( int i )
{
   GOGAME ** pg = ( GOGAME ** ) hb_parptrGC( &s_gcGoFuncs, i );

   if( pg && *pg )
      return *pg;
   hb_errRT_BASE_SubstR( EG_ARG, 3012, NULL, HB_ERR_FUNCNAME, HB_ERR_ARGS_BASEPARAMS );
   return NULL;
}

static int go_point( const GOGAME * g, int x, int y )
{
   if( x == 0 && y == 0 )
      return GO_PASS;
   if( x < 1 || y < 1 || x > g->board.n || y > g->board.n )
      return -1;
   return PT( &g->board, x - 1, y - 1 );
}

HB_FUNC( GO_NEW )
{
   int n = hb_parnidef( 1, 9 );
   GOGAME ** pg;

   if( n < 5 )
      n = 5;
   if( n > GO_MAXN )
      n = GO_MAXN;
   pg = ( GOGAME ** ) hb_gcAllocate( sizeof( GOGAME * ), &s_gcGoFuncs );
   *pg = game_new( n, HB_ISNUM( 2 ) ? hb_parnd( 2 ) : 7.5 );
   hb_retptrGC( pg );
}

HB_FUNC( GO_SETUP )
{
   const char * cOpt = hb_parc( 1 );

   go_init();
   if( cOpt && hb_stricmp( cOpt, "patterns" ) == 0 )
   {
      hb_retl( s_usePat );
      if( HB_ISLOG( 2 ) )
         s_usePat = hb_parl( 2 );
   }
   else if( cOpt && hb_stricmp( cOpt, "book" ) == 0 )
   {
      hb_retl( s_useBook );
      if( HB_ISLOG( 2 ) )
         s_useBook = hb_parl( 2 );
   }
   else if( cOpt && hb_stricmp( cOpt, "threads" ) == 0 )
   {
      hb_retni( s_threads );
      if( HB_ISNUM( 2 ) )
      {
         int n = hb_parni( 2 );
         if( n <= 0 )
            n = go_cpuCount();
         s_threads = n < 1 ? 1 : n > GO_MAXTHREADS ? GO_MAXTHREADS : n;
      }
   }
   else if( cOpt && hb_stricmp( cOpt, "cpus" ) == 0 )
      hb_retni( go_cpuCount() );
   else
      hb_ret();
}

/* GO_BOOKADD( hGame, nWinner [, nMoves ] ) -> nCounted: the moves of the
   game (the first nMoves, default all before BOOK_MAXSTONES stones) counted
   for the book; nWinner 1 black, 2 white */
HB_FUNC( GO_BOOKADD )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      int winner = hb_parni( 2 ), nMax = hb_parnidef( 3, GO_MAXHIST ), i, cnt = 0;
      GOBOARD b;

      go_init();
      board_clear( &b, g->board.n );
      for( i = 0; i < g->nHist && i < nMax && board_stones( &b ) < BOOK_MAXSTONES; i++ )
      {
         book_count( &b, g->hist[ i ], 1.0f, b.toMove == winner ? 1.0f : 0.0f );
         cnt++;
         board_play( &b, g->hist[ i ] );
      }
      hb_retni( cnt );
   }
}

/* GO_BOOKMOVES( hGame ) -> { { nX, nY, nGames, nWins }, ... } the moves of
   the position known to the book (nWins: of the player to move) */
HB_FUNC( GO_BOOKMOVES )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      PHB_ITEM a = hb_itemArrayNew( 0 );
      const GOBOARD * b = &g->board;

      if( s_bookCnt > 0 )
      {
         int syms[ 8 ], nSyms, i;
         HB_U64 pos = book_canon( b, syms, &nSyms );

         for( i = 0; i <= b->nEmpty; i++ )
         {
            int p = i < b->nEmpty ? b->empty[ i ] : GO_PASS;
            GOBOOKE * e = book_find( book_key( pos, sym_point( b->n, p, syms[ 0 ] ) ), 0 );

            if( e )
            {
               PHB_ITEM m = hb_itemArrayNew( 4 );
               hb_arraySetNI( m, 1, p ? p % GO_W : 0 );
               hb_arraySetNI( m, 2, p ? p / GO_W : 0 );
               hb_arraySetND( m, 3, e->games );
               hb_arraySetND( m, 4, e->wins );
               hb_arrayAddForward( a, m );
               hb_itemRelease( m );
            }
         }
      }
      hb_itemReturnRelease( a );
   }
}

HB_FUNC( GO_BOOKSIZE )
{
   hb_retns( ( HB_ISIZ ) s_bookCnt );
}

HB_FUNC( GO_BOOKCLEAR )
{
   if( s_book )
      hb_xfree( s_book );
   s_book = NULL;
   s_bookCap = s_bookCnt = 0;
}

#define BOOK_MAGIC   "HBGOBOOK1"

/* GO_BOOKSAVE( cFile ) -> lOk */
HB_FUNC( GO_BOOKSAVE )
{
   FILE * f = hb_fopen( hb_parcx( 1 ), "wb" );
   int ok = 0;

   if( f )
   {
      HB_SIZE i;
      HB_U64 n = s_bookCnt;

      ok = fwrite( BOOK_MAGIC, 1, sizeof( BOOK_MAGIC ), f ) == sizeof( BOOK_MAGIC ) &&
           fwrite( &n, sizeof( n ), 1, f ) == 1;
      for( i = 0; ok && i < s_bookCap; i++ )
         if( s_book[ i ].key )
            ok = fwrite( &s_book[ i ], sizeof( GOBOOKE ), 1, f ) == 1;
      ok = fclose( f ) == 0 && ok;
   }
   hb_retl( ok );
}

/* GO_BOOKLOAD( cFile ) -> lOk: adds the counts of the file to the book */
HB_FUNC( GO_BOOKLOAD )
{
   FILE * f = hb_fopen( hb_parcx( 1 ), "rb" );
   int ok = 0;

   go_init();
   if( f )
   {
      char magic[ sizeof( BOOK_MAGIC ) ];
      HB_U64 n, i;
      GOBOOKE r;

      if( fread( magic, 1, sizeof( magic ), f ) == sizeof( magic ) &&
          memcmp( magic, BOOK_MAGIC, sizeof( magic ) ) == 0 &&
          fread( &n, sizeof( n ), 1, f ) == 1 )
      {
         ok = 1;
         for( i = 0; i < n; i++ )
         {
            GOBOOKE * e;
            if( fread( &r, sizeof( r ), 1, f ) != 1 )
            {
               ok = 0;
               break;
            }
            e = book_find( r.key, 1 );
            e->games += r.games;
            e->wins += r.wins;
         }
      }
      fclose( f );
   }
   hb_retl( ok );
}

/* GO_FEATURES( hGame [, nSym [, lBytes ] ] ) -> the input planes of the
   position (float32, or bytes 0 / 1 with lBytes) in symmetry nSym 0..7 */
HB_FUNC( GO_FEATURES )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      int n = g->board.n, cnt = GO_NFEAT * n * n, i;
      float * f = ( float * ) hb_xgrab( sizeof( float ) * cnt );

      go_features( &g->board, hb_parni( 2 ) & 7, f );
      if( hb_parl( 3 ) )
      {
         char * c = ( char * ) hb_xgrab( cnt + 1 );
         for( i = 0; i < cnt; i++ )
            c[ i ] = ( char ) ( f[ i ] > 0.5f );
         hb_retclen_buffer( c, cnt );
      }
      else
         hb_retclen( ( const char * ) f, sizeof( float ) * cnt );
      hb_xfree( f );
   }
}

HB_FUNC( GO_NFEATURES )
{
   hb_retni( GO_NFEAT );
}

/* GO_MOVEINDEX( nSize, nX, nY [, nSym ] ) -> 0 .. N*N - 1, the pass N*N:
   the output of a policy network for the move */
HB_FUNC( GO_MOVEINDEX )
{
   int n = hb_parni( 1 ), x = hb_parni( 2 ), y = hb_parni( 3 );

   if( x == 0 || n < 1 || n > GO_MAXN || x > n || y < 1 || y > n )
      hb_retni( n * n );
   else
      hb_retni( sym_index( n, PT( NULL, x - 1, y - 1 ), hb_parni( 4 ) & 7 ) );
}

/* GO_SETPOLICY( aPredictor | NIL [, nWeight, nDepth ] ): the network the
   search asks for the new nodes down to nDepth moves from the root (2)
   (hbnn: NN_PREDICTOR( hModel )); nWeight: how many playouts its opinion
   is worth (40) */
HB_FUNC( GO_SETPOLICY )
{
   PHB_ITEM a = hb_param( 1, HB_IT_ARRAY );

   if( s_polKeep )
   {
      hb_itemRelease( s_polKeep );
      s_polKeep = NULL;
   }
   s_polFunc = NULL;
   s_polCtx = NULL;
   s_polIn = s_polOut = 0;
   if( a && hb_arrayLen( a ) >= 5 && hb_arrayGetPtr( a, 1 ) )
   {
      s_polFunc = ( GO_PREDFUNC ) hb_arrayGetPtr( a, 1 );
      s_polCtx = hb_arrayGetPtr( a, 2 );
      s_polKeep = hb_itemNew( a );
      s_polIn = hb_arrayGetNI( a, 4 );
      s_polOut = hb_arrayGetNI( a, 5 );
   }
   if( HB_ISNUM( 2 ) )
      s_polEq = ( float ) hb_parnd( 2 );
   if( HB_ISNUM( 3 ) )
      s_polDepth = hb_parni( 3 );
   hb_retl( s_polFunc != NULL );
}

/* GO_POLICY( hGame ) -> { p1, ..., pN*N, pPass } the network's view of the
   position, NIL without a policy for this board */
HB_FUNC( GO_POLICY )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      float out[ GO_MAXN * GO_MAXN + 1 ];
      int i, n = g->board.n;

      if( policy_eval( &g->board, out ) )
      {
         PHB_ITEM a = hb_itemArrayNew( n * n + 1 );
         for( i = 0; i <= n * n; i++ )
            hb_arraySetND( a, i + 1, out[ i ] );
         hb_itemReturnRelease( a );
      }
      else
         hb_ret();
   }
}

HB_FUNC( GO_SEED )
{
   s_rnd = ( HB_U64 ) hb_parnint( 1 ) * 0x9E3779B97F4A7C15ULL + 1;
}

HB_FUNC( GO_PLAY )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      int p = go_point( g, hb_parni( 2 ), hb_parni( 3 ) );
      hb_retl( p >= 0 && game_play( g, p ) );
   }
}

HB_FUNC( GO_LEGAL )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      int p = go_point( g, hb_parni( 2 ), hb_parni( 3 ) );
      hb_retl( p >= 0 && board_legal( &g->board, p, g->board.toMove ) &&
               ! game_superko( g, &g->board, p ) );
   }
}

HB_FUNC( GO_UNDO )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      if( g->nHist > 0 )
      {
         game_replay( g, g->nHist - 1 );
         g->root = -1;
         hb_retl( HB_TRUE );
      }
      else
         hb_retl( HB_FALSE );
   }
}

HB_FUNC( GO_INFO )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      PHB_ITEM a = hb_itemArrayNew( 9 );
      int last = g->nHist > 0 ? g->hist[ g->nHist - 1 ] : -1;

      hb_arraySetNI( a, 1, g->board.n );
      hb_arraySetND( a, 2, g->komi );
      hb_arraySetNI( a, 3, g->board.toMove );
      hb_arraySetNI( a, 4, g->nHist );
      hb_arraySetNI( a, 5, g->board.caps[ BLACK ] );
      hb_arraySetNI( a, 6, g->board.caps[ WHITE ] );
      hb_arraySetNI( a, 7, last > 0 ? last % GO_W : last == 0 ? 0 : -1 );
      hb_arraySetNI( a, 8, last > 0 ? last / GO_W : last == 0 ? 0 : -1 );
      hb_arraySetNI( a, 9, g->board.passes );
      hb_itemReturnRelease( a );
   }
}

HB_FUNC( GO_BOARD )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      int n = g->board.n, x, y, k = 0;
      char * s = ( char * ) hb_xgrab( n * n + 1 );

      for( y = 0; y < n; y++ )
         for( x = 0; x < n; x++ )
         {
            int c = g->board.c[ PT( &g->board, x, y ) ];
            s[ k++ ] = c == BLACK ? 'X' : c == WHITE ? 'O' : '.';
         }
      hb_retclen_buffer( s, n * n );
   }
}

HB_FUNC( GO_HISTORY )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      PHB_ITEM a = hb_itemArrayNew( g->nHist );
      int i;

      for( i = 0; i < g->nHist; i++ )
      {
         PHB_ITEM m = hb_arrayGetItemPtr( a, i + 1 );
         int p = g->hist[ i ];

         hb_arrayNew( m, 2 );
         hb_arraySetNI( m, 1, p ? p % GO_W : 0 );
         hb_arraySetNI( m, 2, p ? p / GO_W : 0 );
      }
      hb_itemReturnRelease( a );
   }
}

HB_FUNC( GO_KOMI )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      hb_retnd( g->komi );
      if( HB_ISNUM( 2 ) )
      {
         g->komi = hb_parnd( 2 );
         g->root = -1;
      }
   }
}

/* the search of one thread: its own tree until tEnd */
typedef struct
{
   GOGAME *   g;
   HB_MAXUINT tEnd;
   HB_U64     seed;
} GOWORK;

static void think_run( GOGAME * g, HB_MAXUINT tEnd )
{
   int i;

   if( g->root < 0 || g->nodes[ g->root ].nChild <= 0 )
      return;
   do
   {
      for( i = 0; i < 64; i++ )
         tree_simulate( g );
   }
   while( hb_dateMilliSeconds() < tEnd );
}

static void think_thread( void * p )
{
   GOWORK * w = ( GOWORK * ) p;

   s_rnd = w->seed;              /* thread-local: its own playouts */
   think_run( w->g, w->tEnd );
}

HB_FUNC( GO_THINK )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      HB_MAXUINT tEnd = hb_dateMilliSeconds() + ( HB_MAXUINT ) hb_parnldef( 2, 1000 );
      PHB_ITEM a = hb_itemArrayNew( 6 );
      int i, k, nAux = s_threads - 1, best = -1, lNew = hb_parldef( 3, HB_TRUE ), nRun = 1;
      GOWORK work[ GO_MAXTHREADS ];
      void * th[ GO_MAXTHREADS ];
      int fresh = g->root < 0 || lNew;
      long playouts;
      float bv = -1, sReal[ GO_AREA ], sVis[ GO_AREA ], sWin[ GO_AREA ];

      if( fresh )
         game_tree_reset( g );
      /* the other trees: made and reset here, in the main thread (memory,
         the network's first call); trees no longer used are freed */
      for( i = 0; i < GO_MAXTHREADS; i++ )
      {
         GOGAME * x = g->aux[ i ];
         if( i < nAux )
         {
            if( ! x )
            {
               x = g->aux[ i ] = ( GOGAME * ) hb_xgrabz( sizeof( GOGAME ) );
               x->root = -1;
            }
            if( x->root < 0 || fresh )
            {
               game_copy_state( x, g );
               game_tree_reset( x );
            }
         }
         else if( x )
         {
            game_free( x );
            g->aux[ i ] = NULL;
         }
      }
      if( g->nodes[ g->root ].nChild > 0 )
      {
         for( i = 0; i < nAux; i++ )
         {
            work[ i ].g = g->aux[ i ];
            work[ i ].tEnd = tEnd;
            work[ i ].seed = go_rand64() | 1;
            th[ i ] = go_threadStart( think_thread, &work[ i ] );
         }
         think_run( g, tEnd );
         for( i = 0; i < nAux; i++ )
            if( th[ i ] )
            {
               go_threadJoin( th[ i ] );
               nRun++;
            }
      }
      else
         for( i = 0; i < nAux; i++ )
            th[ i ] = NULL;

      /* the move searched most in all the trees: real simulations, not the
         priors (a move the book knows as lost has many prior visits). A
         root that followed a move was expanded without the superko check */
      playouts = g->playouts;
      for( i = 0; i < nAux; i++ )
         if( th[ i ] )
            playouts += g->aux[ i ]->playouts;
      {
         memset( sReal, 0, sizeof( sReal ) );
         memset( sVis, 0, sizeof( sVis ) );
         memset( sWin, 0, sizeof( sWin ) );
         for( k = -1; k < nAux; k++ )
         {
            GOGAME * t = k < 0 ? g : g->aux[ k ];
            const GONODE * r;
            if( k >= 0 && ! th[ k ] )
               continue;
            r = &t->nodes[ t->root ];
            for( i = 0; i < r->nChild; i++ )
            {
               const GONODE * c = &t->nodes[ r->first + i ];
               sReal[ c->move ] += ( float ) c->real;
               sVis[ c->move ] += c->visits;
               sWin[ c->move ] += c->wins;
            }
         }
         for( i = 0; i < g->nodes[ g->root ].nChild; i++ )
         {
            int mv = g->nodes[ g->nodes[ g->root ].first + i ].move;
            if( sReal[ mv ] > bv && ! game_superko( g, &g->board, mv ) )
            {
               bv = sReal[ mv ];
               best = mv;
            }
         }
         hb_arraySetNL( a, 1, playouts );
         if( best >= 0 )
         {
            hb_arraySetNI( a, 2, best ? best % GO_W : 0 );
            hb_arraySetNI( a, 3, best ? best / GO_W : 0 );
            hb_arraySetND( a, 4, sVis[ best ] > 0 ? sWin[ best ] / sVis[ best ] : 0.5 );
            hb_arraySetNI( a, 5, ( int ) sReal[ best ] );
         }
         else
         {
            hb_arraySetNI( a, 2, 0 );
            hb_arraySetNI( a, 3, 0 );
            hb_arraySetND( a, 4, 0.5 );
            hb_arraySetNI( a, 5, 0 );
         }
         hb_arraySetNI( a, 6, nRun );
      }
      hb_itemReturnRelease( a );
   }
}

/* ownership: from playouts of the current position */
HB_FUNC( GO_OWNER )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      int n = g->board.n, np = hb_parnidef( 2, 500 ), i, x, y;
      int * own = ( int * ) hb_xgrabz( sizeof( int ) * GO_AREA );
      PHB_ITEM a = hb_itemArrayNew( n * n );

      for( i = 0; i < np; i++ )
      {
         GOBOARD b = g->board;
         b.passes = 0;
         playout( &b, NULL );
         for( y = 0; y < n; y++ )
            for( x = 0; x < n; x++ )
            {
               int p = PT( &b, x, y ), c = b.c[ p ];
               if( c == EMPTY )
               {
                  int d, nb = 0, nw = 0;
                  for( d = 0; d < 4; d++ )
                  {
                     int k = b.c[ p + s_dir[ d ] ];
                     if( k == BLACK ) nb++;
                     else if( k == WHITE ) nw++;
                  }
                  c = nb && ! nw ? BLACK : nw && ! nb ? WHITE : EMPTY;
               }
               own[ p ] += c == BLACK ? 1 : c == WHITE ? -1 : 0;
            }
      }
      for( y = 0; y < n; y++ )
         for( x = 0; x < n; x++ )
            hb_arraySetND( a, y * n + x + 1, np > 0 ? ( double ) own[ PT( &g->board, x, y ) ] / np : 0 );
      hb_xfree( own );
      hb_itemReturnRelease( a );
   }
}

/* area score with the dead stones removed: black - white - komi */
HB_FUNC( GO_SCORE )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      GOBOARD b = g->board;
      const char * dead = hb_parc( 2 );
      int n = b.n, x, y, s = 0;
      unsigned char seen[ GO_AREA ];
      short stack[ GO_AREA ];

      if( dead && ( int ) hb_parclen( 2 ) >= n * n )
         for( y = 0; y < n; y++ )
            for( x = 0; x < n; x++ )
               if( dead[ y * n + x ] == 'x' )
                  b.c[ PT( &b, x, y ) ] = EMPTY;
      /* empty regions: to the color that alone borders them */
      memset( seen, 0, sizeof( seen ) );
      for( y = 0; y < n; y++ )
         for( x = 0; x < n; x++ )
         {
            int p = PT( &b, x, y );
            if( b.c[ p ] == BLACK )
               s++;
            else if( b.c[ p ] == WHITE )
               s--;
            else if( ! seen[ p ] )
            {
               int sp = 0, cnt = 0, nb = 0, nw = 0;
               stack[ sp++ ] = ( short ) p;
               seen[ p ] = 1;
               while( sp > 0 )
               {
                  int q = stack[ --sp ], d;
                  cnt++;
                  for( d = 0; d < 4; d++ )
                  {
                     int r = q + s_dir[ d ], c = b.c[ r ];
                     if( c == EMPTY && ! seen[ r ] )
                     {
                        seen[ r ] = 1;
                        stack[ sp++ ] = ( short ) r;
                     }
                     else if( c == BLACK )
                        nb = 1;
                     else if( c == WHITE )
                        nw = 1;
                  }
               }
               if( nb && ! nw )
                  s += cnt;
               else if( nw && ! nb )
                  s -= cnt;
            }
         }
      hb_retnd( s - g->komi );
   }
}

/* a check of the incremental liberties against a count from scratch
   (tests): .T. when they agree */
HB_FUNC( GO_CHECK )
{
   GOGAME * g = go_param( 1 );

   if( g )
   {
      const GOBOARD * b = &g->board;
      int n = b->n, x, y, ok = 1;

      for( y = 0; y < n && ok; y++ )
         for( x = 0; x < n && ok; x++ )
         {
            int p = PT( b, x, y ), c = b->c[ p ];
            if( c == BLACK || c == WHITE )
            {
               int h = b->head[ p ];
               if( h == p )
               {
                  /* count real liberties of this group */
                  int libsReal = 0, s = p, d, pseudo = 0;
                  unsigned char mark[ GO_AREA ];
                  memset( mark, 0, sizeof( mark ) );
                  do
                  {
                     for( d = 0; d < 4; d++ )
                     {
                        int q = s + s_dir[ d ];
                        if( b->c[ q ] == EMPTY )
                        {
                           pseudo++;
                           if( ! mark[ q ] )
                           {
                              mark[ q ] = 1;
                              libsReal++;
                           }
                        }
                     }
                     if( b->head[ s ] != h || b->c[ s ] != c )
                        ok = 0;
                     s = b->next[ s ];
                  }
                  while( s != p );
                  if( pseudo != b->libs[ h ] || libsReal == 0 ||
                      ( libsReal == 1 ) != ( group_atari( b, h ) != 0 ) )
                     ok = 0;
               }
            }
         }
      hb_retl( ok );
   }
}
