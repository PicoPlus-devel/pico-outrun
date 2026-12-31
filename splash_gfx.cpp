// The splash screen of the graphical menu
#include "menu_gfx.h"
#if FRENS_GFX_MENU
#include "splash_picture.h"
#include "repo_code.h"

void splashPage(MenuGfx::Splash &page)
{
    static const MenuGfx::Credit credits[] = {
        {"Cannonball engine", "Chris White"},
        {nullptr, "and the Cannonball team"},
        {"Pico port", "@frenskefrens"},
        {"HDMI driver", "fliperama86"},
        {"NES/WII controllers", "@PaintYourDragon"},
        {nullptr, "@adafruit"},
    };
    page.picture = &splashPicture;
    page.clip = &splashPictureClip;
    page.title = "Pico-OutRun";
    page.subtitle = "OutRun arcade port";
    page.credits = credits;
    page.creditCount = sizeof(credits) / sizeof(credits[0]);
    page.link = "github.com/PicoPlus-devel/pico-outrun";
    page.repo = &repoCode;
}
#endif
