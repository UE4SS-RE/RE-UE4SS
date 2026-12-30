#ifdef _WIN32
#include <windows.h>
#else
#define _GNU_SOURCE
#include <pthread.h>
#endif
#include "lua.h"

#ifdef _WIN32

static struct {
    CRITICAL_SECTION LockSct;
    BOOL Init;
} Gl;

void LuaLockInitial(lua_State* L)
{
    if (!Gl.Init)
    {
        /* Create a mutex */
        InitializeCriticalSection(&Gl.LockSct);
        Gl.Init = TRUE;
    }
}

void LuaLock(lua_State* L)
{
    LuaLockInitial(L);
    /* Wait for control of mutex */
    EnterCriticalSection(&Gl.LockSct);
}

void LuaUnlock(lua_State* L)
{
    /* Release control of mutex */
    LeaveCriticalSection(&Gl.LockSct);
}
#else
/* Recursive, like a critical section */
static pthread_mutex_t LockMutex = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;

void LuaLockInitial(lua_State* L)
{
}

void LuaLock(lua_State* L)
{
    pthread_mutex_lock(&LockMutex);
}

void LuaUnlock(lua_State* L)
{
    pthread_mutex_unlock(&LockMutex);
}
#endif
