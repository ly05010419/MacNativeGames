/* Mac settings-panel amiibo library: keep the player's files in their game settings, not in the app bundle. */
static NSArray<NSString *> *amiiboFiles;
static NSString *amiiboFolder(void) {
    const char *controls = getenv("TOTK_CONTROLS");
    if (!controls || !strchr(controls, '/')) return nil;
    return [[[@(controls) stringByDeletingLastPathComponent] stringByAppendingPathComponent:@"amiibo"] copy];
}
static void settings_amiibo_load(void) {
    NSString *folder = amiiboFolder();
    NSArray<NSString *> *names = folder ? [NSFileManager.defaultManager contentsOfDirectoryAtPath:folder error:nil] : nil;
    names = [names sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
    NSMutableArray<NSString *> *paths = [NSMutableArray array];
    for (NSString *name in names) {
        if (![name.pathExtension.lowercaseString isEqualToString:@"bin"]) continue;
        NSString *path = [folder stringByAppendingPathComponent:name];
        if (runtime_amiibo_valid(path.fileSystemRepresentation)) [paths addObject:path];
    }
    amiiboFiles = [paths copy];
    const char **cpaths = paths.count ? calloc(paths.count, sizeof *cpaths) : NULL;
    if (paths.count && !cpaths) return;
    for (NSUInteger i = 0; i < paths.count; i++) cpaths[i] = paths[i].fileSystemRepresentation;
    runtime_amiibo_queue_set(cpaths, paths.count);
    free(cpaths);
}
static void settings_amiibo_import(void) {
    NSString *folder = amiiboFolder();
    if (!folder) { settings_footer_note(settings_text("未找到游戏设置文件夹","Game settings folder not found"), YES); return; }
    NSOpenPanel *panel = NSOpenPanel.openPanel;
    panel.message = settings_text("选择您自己的 amiibo 原始 .bin 文件，可多选","Select your own raw amiibo .bin files (multiple selection)");
    panel.allowsMultipleSelection = YES;
    panel.canChooseDirectories = NO;
    if ([panel runModal] != NSModalResponseOK) return;
    NSFileManager *fm = NSFileManager.defaultManager;
    NSError *error = nil;
    if (![fm createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:@{NSFilePosixPermissions:@0700} error:&error]) {
        settings_footer_note(error.localizedDescription, YES); return;
    }
    unsigned imported = 0, skipped = 0;
    NSUInteger serial = 0;
    for (NSString *name in [fm contentsOfDirectoryAtPath:folder error:nil]) {
        NSUInteger current = (NSUInteger)name.integerValue;
        if (current > serial && current < 1000000) serial = current;
    }
    for (NSURL *file in panel.URLs) {
        if (![file.pathExtension.lowercaseString isEqualToString:@"bin"] || !runtime_amiibo_valid(file.fileSystemRepresentation)) { skipped++; continue; }
        NSString *base = file.URLByDeletingPathExtension.lastPathComponent;
        if (base.length > 70) base = [base substringToIndex:70];
        NSString *name = [NSString stringWithFormat:@"%06lu-%@.bin",(unsigned long)++serial,base];
        NSString *destination = [folder stringByAppendingPathComponent:name];
        if (![fm copyItemAtPath:file.path toPath:destination error:&error]) { skipped++; continue; }
        imported++;
    }
    settings_amiibo_load();
    settings_footer_note([NSString stringWithFormat:settings_text("已导入 %u 个，跳过 %u 个无效文件","Imported %u, skipped %u invalid files"),imported,skipped], skipped>0);
    settings_refresh_all();
}
static TOTKSettingRow *settings_amiibo_button_row(NSString *title, NSString *(^status)(void), NSString *button, void (^action)(void)) {
    TOTKSettingRow *row=[TOTKSettingRow new];
    row.title=title;row.text=status;row.buttonTitle=button;row.buttonAction=action;row.page=SETTINGS_PAGE_AMIIBO;
    return row;
}
static void settings_amiibo_rows(NSMutableArray<TOTKSettingRow *> *rows) {
    [rows addObject:settings_amiibo_button_row(settings_text("amiibo 文件","amiibo files"), ^NSString *{
        return [NSString stringWithFormat:settings_text("%lu 个已导入","%lu imported"),(unsigned long)amiiboFiles.count];
    },settings_text("批量导入…","Import…"),^{settings_amiibo_import();})];
    [rows addObject:settings_amiibo_button_row(settings_text("下一个","Next"), ^NSString *{
        if (!amiiboFiles.count) return settings_text("先导入文件","Import files first");
        NSString *file=amiiboFiles[runtime_amiibo_queue_next_index()%amiiboFiles.count].lastPathComponent;
        return runtime_amiibo_present() ? settings_text("读取中，请等待移开","On reader; wait for removal") : file;
    },settings_text("扫描","Scan"),^{
        int result=runtime_amiibo_next();
        settings_footer_note(result>0?settings_text("已放上读卡器，等待游戏读取","On reader; waiting for game"):
            result<0?settings_text("读卡器上已有 amiibo","An amiibo is already on the reader"):
            settings_text("无法读取 amiibo 文件","Could not read amiibo file"),result<=0);
        settings_refresh_all();
    })];
    [rows addObject:settings_amiibo_button_row(settings_text("读卡器","Reader"), ^NSString *{
        return runtime_amiibo_present()?settings_text("amiibo 在读卡器上","amiibo on reader"):settings_text("空","Empty");
    },settings_text("移开","Remove"),^{runtime_amiibo_remove();settings_refresh_all();})];
    [rows addObject:settings_amiibo_button_row(settings_text("重刷当前 amiibo","Rescan current amiibo"), ^NSString *{
        return settings_text("重复读取最近一次使用的 amiibo","Read the last amiibo again");
    },settings_text("重刷","Rescan"),^{
        int result=runtime_amiibo_rescan_current();
        settings_footer_note(result>0?settings_text("已放上读卡器，等待游戏读取","On reader; waiting for the game"):
            result<0?settings_text("当前 amiibo 正在写入应用区","The current amiibo application area is being written"):
            settings_text("没有可重刷的 amiibo","No amiibo to rescan"),result<=0);
        settings_refresh_all();
    })];
    NSMutableArray<NSString *> *buttons=[NSMutableArray arrayWithObject:settings_text("未设置（默认）","Unassigned (default)")];
    NSMutableArray<NSNumber *> *values=[NSMutableArray arrayWithObject:@(-1)];
#ifdef MNG_SWITCH2_PRO
    [buttons addObject:@"Switch 2 Pro GL"]; [values addObject:@(SWITCH2_PRO_GL)];
    [buttons addObject:@"Switch 2 Pro GR"]; [values addObject:@(SWITCH2_PRO_GR)];
#endif
    for(int i=0;i<=CONTROLLER_SWITCH_BUTTONS;i++) {
        if(i==runtime_gamepad_settings_button() || i==runtime_gamepad_screenshot_button() ||
           (runtime_gamepad_settings_button()<0 && (i==4 || i==5))) continue;
        [buttons addObject:settings_pad_button(i,settings_pad_family())];[values addObject:@(i)];
    }
    TOTKSettingRow *bind=settings_row(settings_text("扫描手柄键（不传给游戏）","Scan button (reserved from game)"),buttons,values,
        ^int{return runtime_gamepad_amiibo_button();},^(int v){runtime_gamepad_amiibo_button_set(v);});
    bind.page=SETTINGS_PAGE_AMIIBO;
    [rows addObject:bind];
    [rows addObject:settings_amiibo_button_row(settings_text("已导入文件","Imported files"), ^NSString *{
        return amiiboFiles.count?settings_text("按导入顺序循环","Cycle in import order"):settings_text("尚无文件","No files yet");
    },settings_text("清空…","Clear…"),^{
        if (!amiiboFiles.count) return;
        NSAlert *alert=NSAlert.new;
        alert.messageText=settings_text("删除导入的 amiibo 文件？","Delete imported amiibo files?");
        alert.informativeText=settings_text("只删除本游戏导入的副本，不删除原文件或游戏保存的应用区。","Only imported copies are deleted, not originals or saved application data.");
        [alert addButtonWithTitle:settings_text("删除","Delete")];[alert addButtonWithTitle:settings_text("取消","Cancel")];
        if ([alert runModal] != NSAlertFirstButtonReturn) return;
        for (NSString *path in amiiboFiles) [NSFileManager.defaultManager removeItemAtPath:path error:nil];
        runtime_amiibo_remove();settings_amiibo_load();settings_refresh_all();
    })];
}
