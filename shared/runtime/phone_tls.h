/* Optional local HTTPS. No trust-store changes. Only the public certificate
   in the Share folder goes to the phone. Called on a background queue. */
#pragma once
#import <Network/Network.h>
#import <Security/Security.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

// Autolink the same frameworks as their Clang modules, including in games
// and standalone probes built without modules.
__asm__(".linker_option \"-framework\", \"Network\"\n.linker_option \"-framework\", \"Security\"");

static NSURL *phone_certificate(NSURL *folder) {
    return [folder URLByAppendingPathComponent:@"Share/MNG Phone Controller.cer"];
}

static BOOL phone_openssl(NSURL *dir, NSArray<NSString *> *args, NSData *input, NSData **output) {
    NSTask *task = [NSTask new];
    task.executableURL = [NSURL fileURLWithPath:@"/usr/bin/openssl"];
    task.currentDirectoryURL = dir;
    task.arguments = args;
    task.environment = @{};
    NSPipe *inPipe = [NSPipe pipe], *outPipe = [NSPipe pipe];
    task.standardInput = input ? inPipe : NSFileHandle.fileHandleWithNullDevice;
    task.standardOutput = output ? outPipe : NSFileHandle.fileHandleWithNullDevice;
    task.standardError = NSFileHandle.fileHandleWithNullDevice;
    if (![task launchAndReturnError:nil]) return NO;
    if (input) {
        [inPipe.fileHandleForWriting writeData:input error:nil];
        [inPipe.fileHandleForWriting closeFile];
    }
    if (output) *output = [outPipe.fileHandleForReading readDataToEndOfFile];
    [task waitUntilExit];
    return task.terminationStatus == 0;
}

static BOOL phone_issue(NSURL *dir, NSString *ip) {
    // Keep the one-use CA key in memory. Sign one IP-specific server cert,
    // then discard the signing key. The game never needs to be a CA again.
    NSString *config = [NSString stringWithFormat:
        @"[req]\ndistinguished_name=dn\n[dn]\n[ca]\nbasicConstraints=critical,CA:TRUE,pathlen:0\n"
         "keyUsage=critical,keyCertSign,cRLSign\nsubjectKeyIdentifier=hash\n"
         "[server]\nbasicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature,keyEncipherment\n"
         "extendedKeyUsage=serverAuth\nsubjectAltName=IP:%@\nauthorityKeyIdentifier=keyid\n", ip];
    NSURL *share = [dir URLByAppendingPathComponent:@"Share"];
    if (![NSFileManager.defaultManager createDirectoryAtURL:share withIntermediateDirectories:NO attributes:nil error:nil] ||
        ![config writeToURL:[dir URLByAppendingPathComponent:@"openssl.cnf"] atomically:YES encoding:NSASCIIStringEncoding error:nil]) return NO;
    NSString *name = [NSString stringWithFormat:@"/CN=MNG Pad %@ %@", ip, [NSUUID.UUID.UUIDString substringToIndex:8]];
    NSData *ca = nil;
    return phone_openssl(dir, @[@"genrsa", @"2048"], nil, &ca) && ca.length &&
        phone_openssl(dir, @[@"req", @"-new", @"-x509", @"-config", @"openssl.cnf", @"-extensions", @"ca",
            @"-subj", name, @"-key", @"/dev/stdin", @"-sha256", @"-days", @"90", @"-out", @"ca.pem"], ca, NULL) &&
        phone_openssl(dir, @[@"req", @"-new", @"-config", @"openssl.cnf", @"-newkey", @"rsa:2048", @"-nodes",
            @"-subj", [@"/CN=" stringByAppendingString:ip], @"-keyout", @"key.pem", @"-out", @"request"], nil, NULL) &&
        phone_openssl(dir, @[@"x509", @"-req", @"-in", @"request", @"-CA", @"ca.pem", @"-CAkey", @"/dev/stdin",
            @"-CAcreateserial", @"-sha256", @"-days", @"90", @"-extfile", @"openssl.cnf", @"-extensions", @"server",
            @"-out", @"server.pem"], ca, NULL) &&
        phone_openssl(dir, @[@"x509", @"-in", @"ca.pem", @"-outform", @"DER", @"-out", phone_certificate(dir).path], nil, NULL) &&
        phone_openssl(dir, @[@"pkcs12", @"-export", @"-in", @"server.pem", @"-inkey", @"key.pem",
            @"-passout", @"pass:mng", @"-out", @"server.p12"], nil, NULL);
}

static NSData *phone_credentials(NSURL *folder, NSString *ip) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSURL *p12 = [folder URLByAppendingPathComponent:@"server.p12"];
    if (![fm fileExistsAtPath:p12.path] || !phone_openssl(folder, @[@"x509", @"-inform", @"DER",
            @"-in", phone_certificate(folder).path, @"-checkend", @"60", @"-noout"], nil, NULL)) {
        NSDictionary *permissions = @{NSFilePosixPermissions:@0700};
        NSURL *tmp = [folder URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
        if (![fm createDirectoryAtURL:tmp withIntermediateDirectories:NO attributes:permissions error:nil]) return nil;
        NSURL *key = [tmp URLByAppendingPathComponent:@"server.p12"];
        NSURL *share = [folder URLByAppendingPathComponent:@"Share"];
        BOOL issued = phone_issue(tmp, ip) && !chmod(key.fileSystemRepresentation, 0600) &&
            [fm createDirectoryAtURL:share withIntermediateDirectories:YES attributes:permissions error:nil] &&
            [fm replaceItemAtURL:p12 withItemAtURL:key backupItemName:nil options:NSFileManagerItemReplacementUsingNewMetadataOnly
               resultingItemURL:nil error:nil] &&
            [[NSData dataWithContentsOfURL:phone_certificate(tmp)] writeToURL:phone_certificate(folder) atomically:YES];
        [fm removeItemAtURL:tmp error:nil];
        if (!issued) return nil;
    }
    return [NSData dataWithContentsOfURL:p12];
}

static sec_identity_t phone_identity(NSURL *folder, NSString *ip) {
    struct in_addr addr;
    if (inet_pton(AF_INET, ip.UTF8String, &addr) != 1 || !addr.s_addr) return nil;
    if (![NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES
                                                attributes:@{NSFilePosixPermissions:@0700} error:nil]) return nil;
    // Two games starting together must publish the same certificate and key.
    int lock = open(folder.fileSystemRepresentation, O_RDONLY | O_DIRECTORY | O_EXLOCK | O_CLOEXEC);
    if (lock < 0) return nil;
    NSData *data = phone_credentials(folder, ip);
    close(lock);
    if (!data) return nil;
    // The PKCS#12 passphrase is for format compatibility. Filesystem
    // permissions protect the key. Import it only into this process.
    NSDictionary *opts = @{(__bridge id)kSecImportExportPassphrase:@"mng", (__bridge id)kSecImportToMemoryOnly:@YES};
    CFArrayRef items = NULL;
    OSStatus result = SecPKCS12Import((__bridge CFDataRef)data, (__bridge CFDictionaryRef)opts, &items);
    NSArray *entries = CFBridgingRelease(items);
    if (result != errSecSuccess || !entries.count) return nil;
    SecIdentityRef identity = (__bridge SecIdentityRef)entries.firstObject[(__bridge id)kSecImportItemIdentity];
    return identity ? sec_identity_create(identity) : nil;
}
