/* Host-side test of version comparison, release parsing and zip unpacking:
 *   make -f tests/Makefile.host build/host_test && ./build/host_test [releases.json] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "miniz.h"
#include "wiiuupdate_internal.h"

static int failures;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                                         \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static int file_is(const char *path, const char *want)
{
    char got[64] = "";
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fread(got, 1, sizeof got - 1, f);
    fclose(f);
    return !strcmp(got, want);
}

static int stop_at_last_file(void *ctx, unsigned long long done, unsigned long long total)
{
    (void)ctx;
    return done == total;
}

static void make_zip(const char *zip, const char *const *entries)
{
    mz_zip_archive zw;
    memset(&zw, 0, sizeof zw);
    CHECK(mz_zip_writer_init_file(&zw, zip, 0));
    for (; *entries; entries += 2)
        mz_zip_writer_add_mem(&zw, entries[0], entries[1], strlen(entries[1]), MZ_DEFAULT_COMPRESSION);
    mz_zip_writer_finalize_archive(&zw);
    mz_zip_writer_end(&zw);
}

int main(int argc, char **argv)
{
    CHECK(WIIUUPDATE_CompareVersions("v1.10", "1.9.2") > 0);
    CHECK(WIIUUPDATE_CompareVersions("v1.0", "1.0.0") == 0);
    CHECK(WIIUUPDATE_CompareVersions("1.0", "v1.0.1") < 0);
    CHECK(WIIUUPDATE_CompareVersions("v2.0-beta", "2.0") == 0);

    char tag[48];
    const char *json =
        "[{\"tag_name\":\"latest\",\"prerelease\":false},"
        "{\"tag_name\":\"v1.1.0\",\"draft\":false,\"prerelease\":false,\"body\":\"x \\\"tag_name\\\": \\\"v9\\\"\"},"
        "{\"tag_name\":\"v2.0.0\",\"prerelease\":true},"
        "{\"tag_name\":\"v1.0.0\",\"prerelease\":false}]";
    CHECK(wiiuupdate_newest_tag(json, tag, sizeof tag) == 0);
    CHECK(!strcmp(tag, "v1.1.0"));
    CHECK(wiiuupdate_newest_tag("[]", tag, sizeof tag) < 0);

    /* A release for every console: the Wii U zip wins, the Wii and 3DS ones never do. */
    char asset[256];
    const char *rel =
        "[{\"tag_name\":\"v1.3\",\"assets\":["
        "{\"browser_download_url\":\"https://x/quatric/App-Wii/releases/download/v1.3/App-3DS.zip\"},"
        "{\"browser_download_url\":\"https://x/quatric/App-Wii/releases/download/v1.3/App-Wii.zip\"},"
        "{\"browser_download_url\":\"https://x/quatric/App-Wii/releases/download/v1.3/App.rpx\"},"
        "{\"browser_download_url\":\"https://x/quatric/App-Wii/releases/download/v1.3/App.wuhb\"},"
        "{\"browser_download_url\":\"https://x/quatric/App-Wii/releases/download/v1.3/App-WUP.zip\"},"
        "{\"browser_download_url\":\"https://x/quatric/App-Wii/releases/download/v1.3/App.3dsx\"}],"
        "\"body\":\"\\\"browser_download_url\\\":\\\"https://evil/x-wiiu.zip\\\"\"},"
        "{\"tag_name\":\"v1.2\",\"assets\":[{\"browser_download_url\":\"https://x/App-Wii.zip\"},"
        "{\"browser_download_url\":\"https://x/App.wuhb\"}]},"
        "{\"tag_name\":\"v1.1\",\"assets\":[{\"browser_download_url\":\"https://x/App-WiiU.zip\"}]},"
        "{\"tag_name\":\"v1.0\",\"assets\":[{\"browser_download_url\":\"https://x/App.zip\"},"
        "{\"browser_download_url\":\"https://x/App.rpx\"}]},"
        "{\"tag_name\":\"v0.9\",\"assets\":[{\"browser_download_url\":\"https://x/App-Wii.zip\"},"
        "{\"browser_download_url\":\"https://x/App-3DS.zip\"},{\"browser_download_url\":\"https://x/App.dol\"}]}]";
    CHECK(wiiuupdate_release_asset(rel, "v1.3", asset, sizeof asset) == 0 && strstr(asset, "/App-WUP.zip"));
    CHECK(wiiuupdate_release_asset(rel, "v1.2", asset, sizeof asset) == 0 && !strcmp(asset, "https://x/App.wuhb"));
    CHECK(wiiuupdate_release_asset(rel, "v1.1", asset, sizeof asset) == 0 && !strcmp(asset, "https://x/App-WiiU.zip"));
    CHECK(wiiuupdate_release_asset(rel, "v1.0", asset, sizeof asset) == 0 && !strcmp(asset, "https://x/App.zip"));
    CHECK(wiiuupdate_release_asset(rel, "v0.9", asset, sizeof asset) < 0);
    CHECK(wiiuupdate_release_asset(rel, "v2", asset, sizeof asset) < 0);

    /* Several apps in one release: each takes its own. */
    const char *apps = "[{\"tag_name\":\"v3.0\",\"assets\":["
                       "{\"browser_download_url\":\"https://x/BasiliskIIWiiU-3.0-wiiu.zip\"},"
                       "{\"browser_download_url\":\"https://x/SheepShaverWii-3.0-hbc.zip\"},"
                       "{\"browser_download_url\":\"https://x/SheepShaverWiiU-3.0-wiiu.zip\"}]}]";
    wiiuupdate_asset_name = "sheepshaver";
    CHECK(wiiuupdate_release_asset(apps, "v3.0", asset, sizeof asset) == 0 &&
          !strcmp(asset, "https://x/SheepShaverWiiU-3.0-wiiu.zip"));
    wiiuupdate_asset_name = "BasiliskII";
    CHECK(wiiuupdate_release_asset(apps, "v3.0", asset, sizeof asset) == 0 &&
          !strcmp(asset, "https://x/BasiliskIIWiiU-3.0-wiiu.zip"));
    wiiuupdate_asset_name = "Other";
    CHECK(wiiuupdate_release_asset(apps, "v3.0", asset, sizeof asset) < 0);
    wiiuupdate_asset_name = NULL;

    /* Unpack: only wiiu/apps/<Name>/ lands in the app folder, nothing escapes it. */
    const char *zip = "build/test.zip";
    static const char *const entries[] = {
        "README.md",
        "readme",
        "wiiu/apps/MyApp/MyApp.wuhb",
        "new wuhb",
        "wiiu/apps/MyApp/data/level1.bin",
        "level",
        "wiiu/apps/MyApp/../../escape.txt",
        "bad",
        NULL,
    };
    make_zip(zip, entries);
    char name[64], err[128];
    CHECK(wiiuupdate_zip_app_name(zip, name, sizeof name) == 0 && !strcmp(name, "MyApp"));
    system("rm -rf build/sd && mkdir -p build/sd/wiiu/apps/MyApp && echo old > build/sd/wiiu/apps/MyApp/MyApp.wuhb"
           " && echo keep > build/sd/wiiu/apps/MyApp/settings.txt");
    CHECK(wiiuupdate_extract(zip, "build/sd/wiiu/apps/MyApp", "MyApp.wuhb", NULL, NULL, err, sizeof err) == 0);
    CHECK(file_is("build/sd/wiiu/apps/MyApp/MyApp.wuhb", "new wuhb"));
    struct stat st;
    CHECK(stat("build/sd/wiiu/apps/MyApp/data/level1.bin", &st) == 0);
    CHECK(file_is("build/sd/wiiu/apps/MyApp/settings.txt", "keep\n"));
    CHECK(stat("build/sd/wiiu/apps/MyApp/README.md", &st) != 0);
    CHECK(stat("build/sd/escape.txt", &st) != 0 && stat("build/escape.txt", &st) != 0);
    CHECK(stat("build/sd/wiiu/apps/MyApp/MyApp.wuhb.wutmp", &st) != 0);
    CHECK(wiiuupdate_extract("build/missing.zip", "build/sd/wiiu/apps/MyApp", NULL, NULL, NULL, err, sizeof err) < 0);

    /* Cancelled while unpacking the last file: nothing is replaced and nothing is left behind. */
    system("echo old > build/sd/wiiu/apps/MyApp/MyApp.wuhb && rm build/sd/wiiu/apps/MyApp/data/level1.bin");
    CHECK(wiiuupdate_extract(zip, "build/sd/wiiu/apps/MyApp", "MyApp.wuhb", stop_at_last_file, NULL, err, sizeof err) <
          0);
    CHECK(file_is("build/sd/wiiu/apps/MyApp/MyApp.wuhb", "old\n"));
    CHECK(stat("build/sd/wiiu/apps/MyApp/MyApp.wuhb.wutmp", &st) != 0);
    CHECK(stat("build/sd/wiiu/apps/MyApp/data/level1.bin", &st) != 0);
    CHECK(stat("build/sd/wiiu/apps/MyApp/data/level1.bin.wutmp", &st) != 0);

    /* A copy that was renamed, or moved out of its folder, is updated under its own name. */
    system("rm -rf build/sd && mkdir -p build/sd/wiiu/apps && echo old > build/sd/wiiu/apps/Mine.wuhb");
    CHECK(wiiuupdate_extract(zip, "build/sd/wiiu/apps", "Mine.wuhb", NULL, NULL, err, sizeof err) == 0);
    CHECK(file_is("build/sd/wiiu/apps/Mine.wuhb", "new wuhb"));
    CHECK(stat("build/sd/wiiu/apps/MyApp.wuhb", &st) != 0);

    /* Two candidates: names are left alone. */
    static const char *const two[] = {
        "wiiu/apps/MyApp/MyApp.wuhb", "a", "wiiu/apps/MyApp/MyAppDebug.wuhb", "b", NULL,
    };
    make_zip("build/two.zip", two);
    system("rm -rf build/sd && mkdir -p build/sd/wiiu/apps/X");
    CHECK(wiiuupdate_extract("build/two.zip", "build/sd/wiiu/apps/X", "Mine.wuhb", NULL, NULL, err, sizeof err) == 0);
    CHECK(file_is("build/sd/wiiu/apps/X/MyApp.wuhb", "a") && file_is("build/sd/wiiu/apps/X/MyAppDebug.wuhb", "b"));
    CHECK(stat("build/sd/wiiu/apps/X/Mine.wuhb", &st) != 0);

    /* Replacing works when the target cannot simply be removed. */
    system("mkdir -p build/sd/r && echo new > build/sd/r/new && echo old > build/sd/r/old");
    CHECK(wiiuupdate_replace("build/sd/r/new", "build/sd/r/old") == 0 && file_is("build/sd/r/old", "new\n"));

    /* crash record -> Sentry envelope */
    wiiuupdate_crash_record cr;
    memset(&cr, 0, sizeof cr);
    cr.magic = WIIUUPDATE_CRASH_MAGIC;
    cr.size = sizeof cr;
    snprintf(cr.app, sizeof cr.app, "MyApp");
    snprintf(cr.version, sizeof cr.version, "1.2.3");
    cr.exid = 2;
    cr.pc = 0x02001234;
    cr.nframes = 2;
    cr.frames[0] = 0x02005000;
    cr.frames[1] = 0x02006000;
    cr.check = wiiuupdate_crash_check(&cr);
    CHECK(wiiuupdate_crash_valid(&cr));
    char env[4096];
    int en = wiiuupdate_crash_envelope(&cr, env, sizeof env);
    CHECK(en > 0 && strstr(env, "\"release\":\"MyApp@1.2.3\"") && strstr(env, "PowerPC exception at 0x02001234"));
    CHECK(en > 0 && strstr(env, "\"model\":\"Wii U\"") && strstr(env, "\"instruction_addr\":\"0x02006000\""));
    CHECK(en > 0 && strstr(env, "0x02006000") < strstr(env, "0x02005000")); /* oldest call first */
    CHECK(wiiuupdate_crash_envelope(&cr, env, 100) == -1);
    cr.gpr[3] ^= 1;
    CHECK(!wiiuupdate_crash_valid(&cr) && wiiuupdate_crash_envelope(&cr, env, sizeof env) == -1);
    char curl[300];
    CHECK(wiiuupdate_crash_url("https://abc123@o1.ingest.us.sentry.io/42", curl, sizeof curl) == 0);
    CHECK(strstr(curl, "https://o1.ingest.us.sentry.io/api/42/envelope/") && strstr(curl, "sentry_key=abc123"));
    CHECK(wiiuupdate_crash_url("http://abc@h/1", curl, sizeof curl) == -1);
    CHECK(wiiuupdate_crash_url("https://@h/1", curl, sizeof curl) == -1);

    if (argc > 1) {
        FILE *f = fopen(argv[1], "rb");
        static char buf[1 << 20];
        size_t n = fread(buf, 1, sizeof buf - 1, f);
        buf[n] = 0;
        fclose(f);
        printf("%s -> %s\n", argv[1], wiiuupdate_newest_tag(buf, tag, sizeof tag) ? "(none)" : tag);
        if (!wiiuupdate_newest_tag(buf, tag, sizeof tag) && !wiiuupdate_release_asset(buf, tag, asset, sizeof asset))
            printf("asset: %s\n", asset);
    }
    printf(failures ? "%d failures\n" : "ok\n", failures);
    return failures != 0;
}
