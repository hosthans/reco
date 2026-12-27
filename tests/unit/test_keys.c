#include "platform/keys.h"
#include "reco/reco.h"
#include "test.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int main(void) {
    CHECK(reco_init() == RECO_OK);
    char directory[] = "/tmp/reco-test-XXXXXX";
    CHECK(mkdtemp(directory) != NULL);
    char path[64], link_path[64];
    snprintf(path, sizeof path, "%s/key", directory);
    snprintf(link_path, sizeof link_path, "%s/link", directory);

    uint8_t created[KEYS_SECRET_SIZE], loaded[KEYS_SECRET_SIZE];
    CHECK(keys_load(path, loaded) == -ENOENT);
    CHECK(keys_create(path, created) == 0);
    struct stat info;
    CHECK(stat(path, &info) == 0 && (info.st_mode & 0777) == 0600);
    CHECK(keys_load(path, loaded) == 0);
    CHECK(memcmp(created, loaded, sizeof created) == 0);

    CHECK(keys_create(path, created) == -EEXIST);

    CHECK(symlink(path, link_path) == 0);
    CHECK(keys_load(link_path, loaded) == -ELOOP);

    CHECK(chmod(path, 0640) == 0);
    CHECK(keys_load(path, loaded) == -EPERM);
    CHECK(chmod(path, 0600) == 0);

    CHECK(truncate(path, 10) == 0);
    CHECK(keys_load(path, loaded) == -EINVAL);

    unlink(link_path);
    unlink(path);
    rmdir(directory);
    return TEST_RESULT();
}
