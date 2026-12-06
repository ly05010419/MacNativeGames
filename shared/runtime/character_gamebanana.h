/* GameBanana's records as the 角色替换 page (character_tab.h) reads them: which are listed, whether a download is the file
   GameBanana describes, the game versions a mod is tagged for, its picture. Moved out of character_tab.h (2026-12-05)
   to keep that file under 800 lines; plain Foundation and CommonCrypto. */
#pragma once
#import <Foundation/Foundation.h>
#include <CommonCrypto/CommonDigest.h>   /* character_tab_unlike: GameBanana gives each file's MD5 */

/* No adult content on the page (user 2026-12-04: "去掉 成人 内容"). A mod is listed only when GameBanana itself shows it
   by default (_sInitialVisibility "show": not "warn", a mild rating, nor "hide", nudity or sexual content) and it carries
   no content rating at all (_bHasContentRatings: "Skimpy Attire", "Partial Nudity", "Full Nudity", "Sexual Themes"...);
   a name that says so is left out too, for an author who gave no rating. Nor an obsolete mod. The records are dropped
   before the list is drawn, so their pictures are never fetched. On 2026-12-04 the Models list's top 60 had 7 rated
   ones (6 "hide", 1 "warn"); the Playable Characters list's had none. */
/* What a downloaded file is not that GameBanana says it is (its size, its MD5), or nil: a cut-off or damaged download is
   never handed to the mod tool. GameBanana gives only MD5; it is a check against damage, not a signature. */
static NSString *character_tab_unlike(NSString *path,NSDictionary *file) {
 NSData *data=[NSData dataWithContentsOfFile:path options:NSDataReadingMappedIfSafe error:NULL];
 if(!data)return @"?";
 id size=file[@"_nFilesize"],md5=file[@"_sMd5Checksum"];
 if([size isKindOfClass:NSNumber.class]&&[size longLongValue]>0&&(long long)data.length!=[size longLongValue])
  return [NSString stringWithFormat:@"%.1f / %.1f MB",data.length/1e6,[size doubleValue]/1e6];
 if([md5 isKindOfClass:NSString.class]&&[md5 length]==32){
  unsigned char d[CC_MD5_DIGEST_LENGTH];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  CC_MD5(data.bytes,(CC_LONG)data.length,d);
#pragma clang diagnostic pop
  NSMutableString *hex=[NSMutableString string];for(int i=0;i<CC_MD5_DIGEST_LENGTH;i++)[hex appendFormat:@"%02x",d[i]];
  if(![hex isEqualToString:[md5 lowercaseString]])return @"MD5";
 }
 return nil;
}

static BOOL character_tab_shown(NSDictionary *r) {
 id seen=r[@"_sInitialVisibility"],rated=r[@"_bHasContentRatings"],obsolete=r[@"_bIsObsolete"],name=r[@"_sName"];
 if([obsolete isKindOfClass:NSNumber.class]&&[obsolete boolValue])return NO;
 if([rated isKindOfClass:NSNumber.class]&&[rated boolValue])return NO;
 if([seen isKindOfClass:NSString.class]&&![seen isEqualToString:@"show"])return NO;
 if([name isKindOfClass:NSString.class])
  for(NSString *word in @[@"nsfw",@"nude",@"naked",@"topless",@"hentai",@"lewd",@"18+"])
   if([name rangeOfString:word options:NSCaseInsensitiveSearch].location!=NSNotFound)return NO;
 return YES;
}
/* "1.4.0–1.4.2" from the mod's "Game Version: Version 1.4.2" tags; "" without them. */
static NSString *character_tab_versions(NSDictionary *r) {
 NSMutableArray<NSString *> *v=[NSMutableArray array];
 for(id tag in [r[@"_aTags"] isKindOfClass:NSArray.class]?r[@"_aTags"]:@[])
  if([tag isKindOfClass:NSString.class]&&[tag hasPrefix:@"Game Version: Version "])[v addObject:[tag substringFromIndex:22]];
 return v.count<2?(v.firstObject?:@""):[NSString stringWithFormat:@"%@–%@",v.firstObject,v.lastObject];
}
static NSURL *character_tab_picture_url(NSDictionary *r) {
 NSDictionary *media=[r[@"_aPreviewMedia"] isKindOfClass:NSDictionary.class]?r[@"_aPreviewMedia"]:nil;
 NSArray *images=[media[@"_aImages"] isKindOfClass:NSArray.class]?media[@"_aImages"]:nil;NSDictionary *first=images.firstObject;
 if(![first isKindOfClass:NSDictionary.class]||![first[@"_sBaseUrl"] isKindOfClass:NSString.class])return nil;
 NSString *file=[first[@"_sFile100"] isKindOfClass:NSString.class]?first[@"_sFile100"]:first[@"_sFile"];
 return [file isKindOfClass:NSString.class]?[NSURL URLWithString:[NSString stringWithFormat:@"%@/%@",first[@"_sBaseUrl"],file]]:nil;
}
