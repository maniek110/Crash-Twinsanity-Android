// The movies without FFmpeg: a build made with TWIN_NO_MOVIE (Android without the decoder built, or any build that leaves it
// out: native/CMakeLists.txt's TWIN_NO_MOVIE) has the same Platform::Movie interface, with every movie left unopened, so the game
// goes on without its movies' pictures and sound. The real player is movie/movie.cpp
#include "native.h"
#include "platform/movie.h"

#if defined(TWIN_NO_MOVIE)

void Native::LogMovieLibraries()
{
    Native::Log("movie: this build has no movie decoder (FFmpeg wasn't built): the game's movies aren't played");
}

void Platform::Movie::Construct(Player* player)
{
    // The game made the player's bytes its own: nothing to construct
    (void)player;
}

void Platform::Movie::BeginPresenting(Player* player, void (*present)())
{
    (void)player;
    (void)present;
}

bool Platform::Movie::Open(Player*, const char*, u32, s32, void*)
{
    // Can't open: the game goes on without the movie (its cutscene is skipped, as when the PS2 can't open one)
    return false;
}

void Platform::Movie::StartSound(Player*, f32)
{
}

bool Platform::Movie::Step(Player*)
{
    return false;
}

void Platform::Movie::WaitFrame(Player*)
{
}

void Platform::Movie::QueuePicture(Player*)
{
}

void Platform::Movie::Draw(Player*, const Area&, s32, s32, u32)
{
}

void Platform::Movie::Close(Player*)
{
}

#endif
