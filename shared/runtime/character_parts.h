/* The parts of a mod package the player chooses on the 角色替换 page (character_tab.h; user 2026-12-05 "1"). A download
   with several mods in it (the mod tool's `tab mods contents`: their folders, as paths below the archive) is offered as
   a list to choose from instead of being refused as several: a GameBanana character (KePa WolfLink 3.2) holds 47 folders,
   3 versions to choose one of, each a body, 8 required groups of which exactly one item each must go in ("【必要配置N】",
   the author's words: none or two may stop the mod from working) and optional extras. The rules, from what such a
   package's folders say and nothing about one mod:
   - the parts go in from one folder at a time (a package's versions are its folders): choosing a part of another folder
     clears the others;
   - one part of each required group (its name says 必要配置 N, 必选配置 N or Required N): choosing one clears the other;
   - every required group of the chosen folder has its part before 安装所选 is offered;
   - the parts go in in the list's order (the mod tool's sorted paths: the body before its options), the later winning on
     a shared path, as the author's emulator layering does.
   Plain Foundation: tests/test_cheats.py compiles it on its own. */
#pragma once
#import <Foundation/Foundation.h>

enum { CHARACTER_PARTS_MAX = 24 };   /* tools/builder/mod_find.py MAX_PICK */

/* The required group of a part ("<folder>#<n>"), or nil. */
static NSString *character_parts_group(NSString *name) {
 static NSRegularExpression *re;static dispatch_once_t once;
 dispatch_once(&once,^{re=[NSRegularExpression regularExpressionWithPattern:@"(必要配置|必选配置|Required)\\s*(\\d+)" options:NSRegularExpressionCaseInsensitive error:NULL];});
 NSString *last=name.lastPathComponent;
 NSTextCheckingResult *m=[re firstMatchInString:last options:0 range:NSMakeRange(0,last.length)];
 return m?[NSString stringWithFormat:@"%@#%@",name.stringByDeletingLastPathComponent,[last substringWithRange:[m rangeAtIndex:2]]]:nil;
}
static NSString *character_parts_folder(NSString *name){return name.stringByDeletingLastPathComponent;}

/* A part's name on the page: its folder's name without what every part of its folder starts with ("KePa - WolfLink
   【必要配置2】身体毛色_褐" → "【必要配置2】身体毛色_褐", "KePa - WolfLink Ver3.2" → "Ver3.2"), cut only where a word ends. */
static NSString *character_parts_label(NSArray<NSString *> *names, NSString *name) {
 NSString *folder=character_parts_folder(name),*last=name.lastPathComponent,*common=nil;int n=0;
 for(NSString *o in names)if([character_parts_folder(o) isEqualToString:folder]){
  common=common?[common commonPrefixWithString:o.lastPathComponent options:NSLiteralSearch]:o.lastPathComponent;n++;}
 if(n<2||!common.length||common.length>=last.length)return last;
 NSCharacterSet *breaks=[NSCharacterSet characterSetWithCharactersInString:@" \t_-(【[（"];
 NSUInteger cut=common.length;
 if(![breaks characterIsMember:[last characterAtIndex:cut]]&&![breaks characterIsMember:[last characterAtIndex:cut-1]]){
  NSRange space=[common rangeOfCharacterFromSet:NSCharacterSet.whitespaceCharacterSet options:NSBackwardsSearch];
  cut=space.location==NSNotFound?0:space.location+1;
 }
 NSString *rest=[[last substringFromIndex:cut] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
 return rest.length?rest:last;
}

/* The player pressed name: it goes in or out; going in clears the parts of other folders and the other part of its
   required group. */
static void character_parts_toggle(NSMutableSet<NSString *> *chosen, NSString *name) {
 if([chosen containsObject:name]){[chosen removeObject:name];return;}
 NSString *folder=character_parts_folder(name),*group=character_parts_group(name);
 for(NSString *o in chosen.allObjects)
  if(![character_parts_folder(o) isEqualToString:folder]||(group&&[character_parts_group(o) isEqualToString:group]))[chosen removeObject:o];
 [chosen addObject:name];
}

/* The required groups of the chosen folder with no part chosen, as their numbers ("3、5"); nil when none is missing. */
static NSString *character_parts_missing(NSArray<NSString *> *names, NSSet<NSString *> *chosen) {
 NSString *folder=chosen.count?character_parts_folder(chosen.anyObject):nil;
 if(!folder)return nil;
 NSMutableArray<NSString *> *missing=[NSMutableArray array];NSMutableSet<NSString *> *seen=[NSMutableSet set];
 for(NSString *o in names){
  NSString *group=character_parts_group(o);
  if(!group||![character_parts_folder(o) isEqualToString:folder]||[seen containsObject:group])continue;
  [seen addObject:group];
  BOOL has=NO;for(NSString *c in chosen)has|=[character_parts_group(c) isEqualToString:group];
  if(!has)[missing addObject:[group substringFromIndex:[group rangeOfString:@"#" options:NSBackwardsSearch].location+1]];
 }
 return missing.count?[missing componentsJoinedByString:@"、"]:nil;
}

/* What goes to `tab mods add` as pick: the chosen parts in the list's order. */
static NSArray<NSString *> *character_parts_pick(NSArray<NSString *> *names, NSSet<NSString *> *chosen) {
 NSMutableArray<NSString *> *pick=[NSMutableArray array];
 for(NSString *o in names)if([chosen containsObject:o])[pick addObject:o];
 return pick;
}
