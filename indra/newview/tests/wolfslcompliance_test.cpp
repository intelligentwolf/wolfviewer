#include "../wolfslcompliance.h"

#include <cassert>

int main()
{
    // Wolf-managed hosts (default LibreTranslate endpoints and Wolf services)
    assert(wolfIsWolfManagedHost("https://wolf-grid.com:8080"));
    assert(wolfIsWolfManagedHost("https://www.wolf-grid.com/translate"));
    assert(wolfIsWolfManagedHost("https://WOLF-GRID.COM:8080/languages"));
    assert(wolfIsWolfManagedHost("http://sub.wolf-grid.com/"));
    assert(wolfIsWolfManagedHost("https://wolfstorm.app:8080"));
    assert(wolfIsWolfManagedHost("https://grid.wolfterritories.org:8002"));
    assert(wolfIsWolfManagedHost("wolf-grid.com"));

    // User-supplied external LibreTranslate instances must NOT match Wolf-managed hosts
    assert(!wolfIsWolfManagedHost(""));
    assert(!wolfIsWolfManagedHost("https://libretranslate.com"));
    assert(!wolfIsWolfManagedHost("http://localhost:5000"));
    assert(!wolfIsWolfManagedHost("https://notwolf-grid.com"));
    assert(!wolfIsWolfManagedHost("https://wolf-grid.com.evil.com"));
    assert(!wolfIsWolfManagedHost("https://evil.com/wolf-grid.com"));
    assert(!wolfIsWolfManagedHost("https://evil.com/?next=wolfstorm.app"));

    // Second Life crash detection (must block cross-grid upload to wolf-grid.com)
    assert(wolfIsSecondLifeCrash("Second Life", "", ""));
    assert(wolfIsSecondLifeCrash("Second Life Beta", "", ""));
    assert(wolfIsSecondLifeCrash("second life", "simhost-1234.agni.secondlife.io", ""));
    assert(wolfIsSecondLifeCrash("", "sim123.agni.lindenlab.com", ""));
    assert(wolfIsSecondLifeCrash("", "simhost-abc.aditi.secondlife.io", ""));
    assert(wolfIsSecondLifeCrash("", "", "2026-12-15 INFO login_to_simulator request sent to https://login.agni.lindenlab.com/cgi-bin/login.cgi"));
    assert(wolfIsSecondLifeCrash("", "", "login.aditi.lindenlab.com"));

    // Non-SL grids remain eligible for normal Wolf crash reporting
    assert(!wolfIsSecondLifeCrash("Wolf Territories Grid", "regions1.wolfterritories.org", "https://grid.wolfterritories.org/"));
    assert(!wolfIsSecondLifeCrash("OSGrid", "hg.osgrid.org", "http://hg.osgrid.org:80/"));
    assert(!wolfIsSecondLifeCrash("", "sim.example.org", "http://grid.example.org/login"));
    assert(!wolfIsSecondLifeCrash("", "notsecondlife.io", ""));

    // Inherited Firestorm 3rd-party keys must be rejected even if present in user settings
    assert(wolfEffectivePrimfeedApiKey("").empty());
    assert(wolfEffectivePrimfeedApiKey("xAcXYt8SBius3Lor4wHle8L96PDHYlAZuWYXIYQUdW4b09mjhQUAwiqmWp5UNYXLpq5GSUtuKHuDYLwaueACPkew93l6MRY8jfBKSH09kv0zyGglpky07X7X7Sp4Rzin").empty());
    assert(wolfEffectivePrimfeedApiKey("  wolf-custom-pf-key  ") == "wolf-custom-pf-key");

    assert(wolfEffectiveDiscordAppId("").empty());
    assert(wolfEffectiveDiscordAppId(" 427641535253708801 ").empty());
    assert(wolfEffectiveDiscordAppId("123456789012345678") == "123456789012345678");

    assert(wolfEffectiveFlickrConsumerKey("").empty());
    assert(wolfEffectiveFlickrConsumerKey("daaabff93a967e0f" "37fa18863bb43b29").empty());
    assert(wolfEffectiveFlickrConsumerKey("wolf-flickr-key") == "wolf-flickr-key");

    // Second Life login home page resolution (overrides cached Firestorm / Wolf defaults)
    assert(wolfEffectiveSecondLifeLoginPage("") == "https://secondlife.com/");
    assert(wolfEffectiveSecondLifeLoginPage("http://phoenixviewer.com/app/loginV3/") == "https://secondlife.com/");
    assert(wolfEffectiveSecondLifeLoginPage("https://www.firestormviewer.org/login") == "https://secondlife.com/");
    assert(wolfEffectiveSecondLifeLoginPage("https://www.wolf-grid.com/") == "https://secondlife.com/");
    assert(wolfEffectiveSecondLifeLoginPage("https://secondlife.com/") == "https://secondlife.com/");
    assert(wolfEffectiveSecondLifeLoginPage("https://viewer-splash-v2.secondlife.com/") == "https://viewer-splash-v2.secondlife.com/");

    return 0;
}
