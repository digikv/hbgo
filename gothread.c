/* gothread.c: the OS threads of the search (hbgo). A file of its own so that
 * <windows.h> stays out of gocore.c. The threads run plain C only: they never
 * call the Harbour VM, so a program needs no -mt for them. */

#include "hbapi.h"

#if defined( HB_OS_WIN )
#  include <windows.h>
#  include <process.h>
#else
#  include <pthread.h>
#  include <unistd.h>
#endif

typedef void ( * GO_THREADFUNC )( void * );

typedef struct
{
   GO_THREADFUNC fn;
   void *        arg;
#if defined( HB_OS_WIN )
   HANDLE        h;
#else
   pthread_t     th;
#endif
} GOTHREAD;

#if defined( HB_OS_WIN )
static CRITICAL_SECTION s_lock;
static volatile LONG    s_lockInit = 0;

static unsigned __stdcall go_threadMain( void * p )
{
   GOTHREAD * t = ( GOTHREAD * ) p;
   t->fn( t->arg );
   return 0;
}
#else
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;

static void * go_threadMain( void * p )
{
   GOTHREAD * t = ( GOTHREAD * ) p;
   t->fn( t->arg );
   return NULL;
}
#endif

/* the logical processors of the machine (at least 1) */
int go_cpuCount( void )
{
#if defined( HB_OS_WIN )
   SYSTEM_INFO si;
   GetSystemInfo( &si );
   return si.dwNumberOfProcessors > 0 ? ( int ) si.dwNumberOfProcessors : 1;
#elif defined( _SC_NPROCESSORS_ONLN )
   long n = sysconf( _SC_NPROCESSORS_ONLN );
   return n > 0 ? ( int ) n : 1;
#else
   return 1;
#endif
}

/* starts fn( arg ) in a new thread: a handle for go_threadJoin(), NULL when
   no thread could be made (the caller then runs fn itself). Called by the
   main (Harbour) thread only: hb_xgrab() is not called from the threads. */
void * go_threadStart( GO_THREADFUNC fn, void * arg )
{
   GOTHREAD * t = ( GOTHREAD * ) hb_xgrab( sizeof( GOTHREAD ) );

   t->fn = fn;
   t->arg = arg;
#if defined( HB_OS_WIN )
   t->h = ( HANDLE ) _beginthreadex( NULL, 0, go_threadMain, t, 0, NULL );
   if( t->h )
      return t;
#else
   if( pthread_create( &t->th, NULL, go_threadMain, t ) == 0 )
      return t;
#endif
   hb_xfree( t );
   return NULL;
}

void go_threadJoin( void * h )
{
   GOTHREAD * t = ( GOTHREAD * ) h;

#if defined( HB_OS_WIN )
   WaitForSingleObject( t->h, INFINITE );
   CloseHandle( t->h );
#else
   pthread_join( t->th, NULL );
#endif
   hb_xfree( t );
}

/* one lock for what the threads share (the policy network) */
void go_lock( void )
{
#if defined( HB_OS_WIN )
   if( InterlockedCompareExchange( &s_lockInit, 1, 0 ) == 0 )
   {
      InitializeCriticalSection( &s_lock );
      s_lockInit = 2;
   }
   while( s_lockInit != 2 )
      Sleep( 0 );
   EnterCriticalSection( &s_lock );
#else
   pthread_mutex_lock( &s_lock );
#endif
}

void go_unlock( void )
{
#if defined( HB_OS_WIN )
   LeaveCriticalSection( &s_lock );
#else
   pthread_mutex_unlock( &s_lock );
#endif
}
