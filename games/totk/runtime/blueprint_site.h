/* The 蓝图 page's side of the sharing site (shader-inbox lib/blueprints.js, beside the screenshots' /v1/shots; TOTK_SHOT_URL
   points both at a local server in tests) and of the save's export (Tears of the Kingdom 1.4.3 on the Mac; included by
   blueprint_tab.h). Every request is the player's own doing on the page: the shared list (GET /v1/blueprints?game=&me=, a
   page of 60), the player's own shared entries (…&mine=1), a picture (?what=thumb), one blueprint to import (?what=cai&me=:
   only the game gets the file, user 2026-12-06: "网站上 不支持下载 只能用我的 设置 蓝图tab添加"), a share (POST) and a take
   back (DELETE ?me=). me is the board's random id (board_upload.h): the same anonymous name as the screenshots. */
#pragma once

#define BLUEPRINT_THUMB_BYTES 60000   /* shader-inbox blueprint-validate.js thumbBytes */
#define BLUEPRINT_TIMEOUT 60.0
#define BLUEPRINT_CAI_BYTES 6688      /* the game's blueprint (totk_blueprint.py SIZE) */
/* The site's game for blueprints: Tears of the Kingdom's for the NS2 Edition too (its blueprints are the same file, so
   both share one list; the site knows only "totk", shader-inbox/lib/blueprint-validate.js BLUEPRINT_GAMES). */
#define BLUEPRINT_GAME "totk"

static NSURL *blueprint_url(void) { return [[totk_shot_url() URLByDeletingLastPathComponent] URLByAppendingPathComponent:@"blueprints"]; }
static NSURL *blueprint_item_url(NSString *shareId, NSString *name, NSString *value) {
 if(!shareId.length||shareId.length>18||[shareId rangeOfCharacterFromSet:NSCharacterSet.decimalDigitCharacterSet.invertedSet].location!=NSNotFound)return nil;
 NSURLComponents *url=[NSURLComponents componentsWithURL:[blueprint_url() URLByAppendingPathComponent:shareId] resolvingAgainstBaseURL:NO];
 url.queryItems=@[[NSURLQueryItem queryItemWithName:name value:value]];return url.URL;
}
static NSString *blueprint_http_why(NSData *data, NSURLResponse *response, NSError *error) {
 if(error)return error.localizedDescription;
 NSInteger status=[(NSHTTPURLResponse *)response statusCode];
 id json=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;
 id why=[json isKindOfClass:NSDictionary.class]?json[@"error"]:nil;
 return [why isKindOfClass:NSString.class]?[NSString stringWithFormat:@"HTTP %ld: %@",(long)status,why]:[NSString stringWithFormat:@"HTTP %ld",(long)status];
}
/* The player's shared blueprints: sha256 -> the site's id, and the ones shared without a picture (bare: shared before the
   game had drawn one); nil and why when not read. No id yet: none (nothing asked). */
static void blueprint_fetch_mine(void (^done)(NSDictionary<NSString *,NSString *> *shared, NSSet<NSString *> *bare, NSString *error)) {
 NSString *me=totk_board_id(NO);
 if(!me){dispatch_async(dispatch_get_main_queue(),^{done(@{},[NSSet set],nil);});return;}
 NSURLComponents *url=[NSURLComponents componentsWithURL:blueprint_url() resolvingAgainstBaseURL:NO];
 url.queryItems=@[[NSURLQueryItem queryItemWithName:@"game" value:@BLUEPRINT_GAME],[NSURLQueryItem queryItemWithName:@"me" value:me],
                  [NSURLQueryItem queryItemWithName:@"mine" value:@"1"]];
 NSURLRequest *request=[NSURLRequest requestWithURL:url.URL cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:BLUEPRINT_TIMEOUT];
 [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error){
  NSInteger status=error?0:[(NSHTTPURLResponse *)response statusCode];
  id json=status==200&&data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;
  id list=[json isKindOfClass:NSDictionary.class]&&[json[@"data"] isKindOfClass:NSDictionary.class]?json[@"data"][@"blueprints"]:nil;
  NSMutableDictionary *shared=nil;NSMutableSet *bare=nil;NSString *why=nil;
  if([list isKindOfClass:NSArray.class]){shared=[NSMutableDictionary dictionary];bare=[NSMutableSet set];
   for(id b in list)if([b isKindOfClass:NSDictionary.class]&&[b[@"sha"] isKindOfClass:NSString.class]&&[b[@"id"] isKindOfClass:NSString.class]){
    shared[b[@"sha"]]=b[@"id"];if([b[@"picture"] isEqual:@NO])[bare addObject:b[@"sha"]];}}
  else{why=blueprint_http_why(data,response,error);fprintf(stderr,"[blueprints] the shared list was not read: %s\n",why.UTF8String);}
  dispatch_async(dispatch_get_main_queue(),^{done(shared,bare,why);});
 }] resume];
}
/* The game's picture of an entry as the site's small JPEG (nil: none, or it could not be made small enough). */
static NSString *blueprint_thumb(NSString *pictureFile) {
 if(![pictureFile isKindOfClass:NSString.class])return nil;
 CGImageSourceRef source=CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:pictureFile],NULL);
 if(!source)return nil;
 CGImageRef raw=CGImageSourceCreateImageAtIndex(source,0,NULL);CFRelease(source);
 if(!raw)return nil;
 CGImageRef flat=totk_shot_scaled(raw,TOTK_SHOT_THUMB_EDGE);CGImageRelease(raw);   /* sRGB without alpha (JPEG has none) */
 if(!flat)return nil;
 NSData *jpeg=totk_shot_jpeg_within(flat,0.85,BLUEPRINT_THUMB_BYTES);CGImageRelease(flat);
 return [jpeg base64EncodedStringWithOptions:0];
}
/* POST /v1/blueprints: the site's id of the share (also when it was shared before), or nil and why; on the main queue. */
static void blueprint_post(NSString *cai, NSString *thumb, void (^done)(NSString *shareId, NSString *error)) {
 NSMutableDictionary *body=[@{@"schema":@1,@"game":@BLUEPRINT_GAME,@"board_id":totk_board_id(YES)?:@"",@"cai":cai} mutableCopy];
 if(thumb)body[@"thumb"]=thumb;
 NSMutableURLRequest *request=[NSMutableURLRequest requestWithURL:blueprint_url() cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:BLUEPRINT_TIMEOUT];
 request.HTTPMethod=@"POST";request.HTTPBody=[NSJSONSerialization dataWithJSONObject:body options:0 error:NULL];
 [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
 [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error){
  NSInteger status=error?0:[(NSHTTPURLResponse *)response statusCode];
  id json=status==200&&data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;
  id shareId=[json isKindOfClass:NSDictionary.class]&&[json[@"data"] isKindOfClass:NSDictionary.class]?json[@"data"][@"id"]:nil;
  NSString *why=[shareId isKindOfClass:NSString.class]?nil:blueprint_http_why(data,response,error);
  if(why)fprintf(stderr,"[blueprints] not shared: %s\n",why.UTF8String);else fprintf(stderr,"[blueprints] shared as %s\n",[shareId UTF8String]);
  dispatch_async(dispatch_get_main_queue(),^{done(why?nil:shareId,why);});
 }] resume];
}
/* DELETE /v1/blueprints/<id>?me=<board id>: ok on the main queue. */
static void blueprint_unshare(NSString *shareId, void (^done)(BOOL ok)) {
 NSString *me=totk_board_id(NO);NSURL *url=me?blueprint_item_url(shareId,@"me",me):nil;
 if(!url){dispatch_async(dispatch_get_main_queue(),^{done(NO);});return;}
 NSMutableURLRequest *request=[NSMutableURLRequest requestWithURL:url cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:BLUEPRINT_TIMEOUT];
 request.HTTPMethod=@"DELETE";
 [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error){
  NSInteger status=error?0:[(NSHTTPURLResponse *)response statusCode];
  if(status!=200)fprintf(stderr,"[blueprints] not taken back: %s\n",blueprint_http_why(data,response,error).UTF8String);
  else fprintf(stderr,"[blueprints] took back %s\n",shareId.UTF8String);
  dispatch_async(dispatch_get_main_queue(),^{done(status==200);});
 }] resume];
}

/* One page of the shared list, newest first ({id, name, parts, size_m, picture, me, ...}) and the next page's id; on the
   main queue (nil and why when not read). */
static void blueprint_fetch_list(NSString *before, void (^done)(NSArray<NSDictionary *> *list, NSString *next, NSString *error)) {
 NSURLComponents *url=[NSURLComponents componentsWithURL:blueprint_url() resolvingAgainstBaseURL:NO];
 NSMutableArray *query=[NSMutableArray arrayWithObject:[NSURLQueryItem queryItemWithName:@"game" value:@BLUEPRINT_GAME]];
 NSString *me=totk_board_id(NO);if(me)[query addObject:[NSURLQueryItem queryItemWithName:@"me" value:me]];   /* the player's own marked */
 if(before)[query addObject:[NSURLQueryItem queryItemWithName:@"before" value:before]];
 url.queryItems=query;
 NSURLRequest *request=[NSURLRequest requestWithURL:url.URL cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:BLUEPRINT_TIMEOUT];
 [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error){
  NSInteger status=error?0:[(NSHTTPURLResponse *)response statusCode];
  id json=status==200&&data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;
  NSDictionary *body=[json isKindOfClass:NSDictionary.class]&&[json[@"data"] isKindOfClass:NSDictionary.class]?json[@"data"]:nil;
  NSMutableArray *list=nil;NSString *why=nil,*next=[body[@"next"] isKindOfClass:NSString.class]?body[@"next"]:nil;
  if([body[@"blueprints"] isKindOfClass:NSArray.class]){list=[NSMutableArray array];
   for(id b in body[@"blueprints"])if([b isKindOfClass:NSDictionary.class]&&[b[@"id"] isKindOfClass:NSString.class])[list addObject:b];}
  else{why=blueprint_http_why(data,response,error);fprintf(stderr,"[blueprints] the site's list was not read: %s\n",why.UTF8String);}
  dispatch_async(dispatch_get_main_queue(),^{done(list,next,why);});
 }] resume];
}
/* A shared blueprint's picture (nil: none or not read), kept for the run. */
static void blueprint_fetch_picture(NSString *shareId, void (^done)(NSImage *picture)) {
 static NSCache<NSString *,NSImage *> *pictures;if(!pictures)pictures=[NSCache new];
 NSImage *kept=[pictures objectForKey:shareId];NSURL *url=blueprint_item_url(shareId,@"what",@"thumb");
 if(kept||!url){dispatch_async(dispatch_get_main_queue(),^{done(kept);});return;}
 [[NSURLSession.sharedSession dataTaskWithURL:url completionHandler:^(NSData *data, NSURLResponse *response, NSError *error){
  NSImage *picture=!error&&[(NSHTTPURLResponse *)response statusCode]==200&&data?[[NSImage alloc] initWithData:data]:nil;
  dispatch_async(dispatch_get_main_queue(),^{if(picture)[pictures setObject:picture forKey:shareId];done(picture);});
 }] resume];
}
/* A shared blueprint into the blueprints folder as shared-<id>.cai, checked to be one (6688 bytes, CmbAct), for the import:
   its path, or nil and why; on the main queue. */
static void blueprint_fetch_cai(NSString *shareId, NSString *folder, void (^done)(NSString *path, NSString *error)) {
 NSString *me=totk_board_id(YES);NSURL *url=nil;
 if(me&&blueprint_item_url(shareId,@"what",@"cai")){
  NSURLComponents *c=[NSURLComponents componentsWithURL:blueprint_item_url(shareId,@"what",@"cai") resolvingAgainstBaseURL:NO];
  c.queryItems=@[[NSURLQueryItem queryItemWithName:@"what" value:@"cai"],[NSURLQueryItem queryItemWithName:@"me" value:me]];url=c.URL;}
 if(!url||!folder){dispatch_async(dispatch_get_main_queue(),^{done(nil,settings_text("没有蓝图文件夹","No blueprints folder"));});return;}
 NSURLRequest *request=[NSURLRequest requestWithURL:url cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:BLUEPRINT_TIMEOUT];
 [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error){
  NSInteger status=error?0:[(NSHTTPURLResponse *)response statusCode];
  NSString *why=status!=200?blueprint_http_why(data,response,error)
   :data.length!=BLUEPRINT_CAI_BYTES||memcmp(data.bytes,"CmbAct",6)?settings_text("网站给的不是蓝图","The site did not answer a blueprint"):nil;
  NSString *path=[folder stringByAppendingPathComponent:[NSString stringWithFormat:@"shared-%@.cai",shareId]];
  if(!why){[NSFileManager.defaultManager createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:NULL];
   NSError *write=nil;if(![data writeToFile:path options:NSDataWritingAtomic error:&write])why=write.localizedDescription;}
  if(why)fprintf(stderr,"[blueprints] shared %s not fetched: %s\n",shareId.UTF8String,why.UTF8String);
  else fprintf(stderr,"[blueprints] shared %s fetched to %s\n",shareId.UTF8String,path.UTF8String);
  dispatch_async(dispatch_get_main_queue(),^{done(why?nil:path,why);});
 }] resume];
}

/* ---- the save ---- */
/* The Saves tab's `blueprint_export` for one history entry of the newest slot: {sha256, cai (base64), picture_file, ...} or
   why not; on the main queue. */
static void blueprint_export(NSInteger index, void (^done)(NSDictionary *result, NSString *error)) {
 NSString *py=blueprint_info(@"MNGBuildPython"),*repo=blueprint_info(@"MNGSourceRepo");const char *profile=getenv("TOTK_PROFILE_DIR");
 if(!py||!repo||!profile||!*profile){
  dispatch_async(dispatch_get_main_queue(),^{done(nil,settings_text("这个 App 没有记录打包用的 Python 或源码目录","This app has no record of its build Python or source folder"));});return;}
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:py];task.currentDirectoryURL=[NSURL fileURLWithPath:repo isDirectory:YES];
 task.arguments=@[@"-B",@"-m",@"tools.builder_jobs",@"tab",@"saves",@"blueprint_export",@"--app",NSBundle.mainBundle.bundlePath,
  @"--args",blueprint_json(@{@"profile":@(profile),@"index":@(index)})];
 NSMutableDictionary *env=[NSProcessInfo.processInfo.environment mutableCopy];env[@"MNG_LANG"]=blueprint_lang();task.environment=env;
 NSPipe *out=[NSPipe pipe];task.standardOutput=out;task.standardError=[NSFileHandle fileHandleWithNullDevice];
 task.terminationHandler=^(__unused NSTask *finished){
  NSData *bytes=[out.fileHandleForReading readDataToEndOfFile];
  id json=[NSJSONSerialization JSONObjectWithData:bytes?:[NSData data] options:0 error:NULL];
  NSDictionary *result=[json isKindOfClass:NSDictionary.class]&&[json[@"result"] isKindOfClass:NSDictionary.class]?json[@"result"]:nil;
  id why=[json isKindOfClass:NSDictionary.class]?json[@"error"]:nil;
  NSString *error=result&&[result[@"cai"] isKindOfClass:NSString.class]?nil:[why isKindOfClass:NSString.class]?why:settings_text("读不出这条蓝图","The entry could not be read");
  if(error)fprintf(stderr,"[blueprints] export %ld: %s\n",(long)index,error.UTF8String);
  dispatch_async(dispatch_get_main_queue(),^{done(error?nil:result,error);});
 };
 NSError *error=nil;
 if(![task launchAndReturnError:&error]){NSString *why=error.localizedDescription;dispatch_async(dispatch_get_main_queue(),^{done(nil,why);});}
}
/* What 分享 reads the entry with (a probe points it at its own: no packaged Python in a test). */
static void (*blueprint_tab_export)(NSInteger index, void (^done)(NSDictionary *result, NSString *error))=blueprint_export;
/* The used entries of the history, newest first. */
static NSArray<NSDictionary *> *blueprint_entries(void) {
 NSMutableArray *used=[NSMutableArray array];
 for(NSDictionary *r in blueprint_list(@"history"))if([r[@"order"] integerValue]>=0)[used addObject:r];
 [used sortUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b){return [a[@"order"] compare:b[@"order"]];}];
 return used;
}
static NSString *blueprint_size_text(NSDictionary *row) {
 id m=row[@"size_m"];return [m isKindOfClass:NSNumber.class]?[NSString stringWithFormat:@"%.1f m",[m doubleValue]]:@"";
}
