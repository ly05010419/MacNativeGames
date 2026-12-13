/* Real DAVE sync against synthetic profiles only; no game, personal defaults or real save paths. */
#include "../games/dave/runtime/cloud_save.m"
void runtime_boot_status(const char *stage, const char *detail) { (void)stage; (void)detail; }
int runtime_fs_save_busy(void) { return 0; }

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 5 || argc > 6) return 2;
        NSString *root = @(argv[1]), *profile = @(argv[2]), *uid = @(argv[3]), *mode = @(argv[4]);
        NSString *local = [[profile stringByAppendingPathComponent:@"save"] stringByAppendingPathComponent:uid];
        NSFileManager *fm = NSFileManager.defaultManager;
        [fm createDirectoryAtPath:local withIntermediateDirectories:YES attributes:nil error:nil];
        NSString *progress = [local stringByAppendingPathComponent:@"progress.sav"];
        if ([mode isEqualToString:@"push"] || ![fm fileExistsAtPath:progress]) {
            NSString *text = [mode isEqualToString:@"push"] ? uid : @"local copy";
            [text writeToFile:progress atomically:YES encoding:NSUTF8StringEncoding error:nil];
            if (![mode isEqualToString:@"push"])
                [fm setAttributes:@{NSFileModificationDate: [NSDate dateWithTimeIntervalSince1970:1]} ofItemAtPath:progress error:nil];
        }
        if ([mode isEqualToString:@"newer"])
            [fm setAttributes:@{NSFileModificationDate: [NSDate dateWithTimeIntervalSinceNow:60]} ofItemAtPath:progress error:nil];
        setenv("TOTK_CLOUD_SAVE_DIR", root.fileSystemRepresentation, 1);
        runtime_cloud_save_start(local.fileSystemRepresentation, profile.fileSystemRepresentation);
        if (argc == 6) {
            NSString *late = [[root stringByAppendingPathComponent:@"Users"] stringByAppendingPathComponent:@(argv[5])];
            [fm createDirectoryAtPath:late withIntermediateDirectories:YES attributes:nil error:nil];
        }
        if ([mode isEqualToString:@"push"] || [mode isEqualToString:@"notify"] || argc == 6) {
            runtime_cloud_save_changed();
            runtime_cloud_save_quit();
        }
    }
    return 0;
}
