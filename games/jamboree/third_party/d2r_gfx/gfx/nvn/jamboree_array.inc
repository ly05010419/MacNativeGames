/* The translator lists arguments in id order. Check after each expansion
   so neither a following scalar nor another array can overlap its ids. */
if (aid < 0 || aid >= NVN_REFL_MAXB || [b[@"arg_id"] doubleValue] != aid ||
    o->nb >= NVN_REFL_MAXB || (o->nb && aid <= o->b[o->nb - 1].aid))
    FAIL("invalid or overlapping shader argument id");

/* A variable index into an array of 64-bit combined handles becomes a
   texture array and a sampler array in Metal. A user bank is decimal and
   the base is in 32-bit words (hex). Expand into TEXU/SAMPU bindings. */
NSString *mt = b[@"msl_type"];
if ([mt hasPrefix:@"array<"]) {
    NSString *name = b[@"msl_name"];
    BOOL texture = [k isEqual:@"tex"];
    NSRange comma = [mt rangeOfString:@"," options:NSBackwardsSearch];
    if (reg >= 0 || (!texture && ![k isEqual:@"samp_tex"]) || comma.location == NSNotFound)
        FAIL("unsupported array binding");
    NSString *element = [mt substringWithRange:NSMakeRange(6, comma.location - 6)];
    BOOL cube = [element isEqual:@"texturecube<float>"];
    if (texture ? (!cube && ![element isEqual:@"texture2d<float>"]) : ![element isEqual:@"sampler"])
        FAIL("invalid array element type");
    NSString *length = [mt substringFromIndex:comma.location + 1];
    int count = length.intValue;
    if (count < 1 || count > 32 || aid + count > NVN_REFL_MAXB || o->nb + count > NVN_REFL_MAXB ||
        ![length isEqual:[NSString stringWithFormat:@" %d>", count]]) FAIL("invalid array length");

    const char *idstr = name.UTF8String;
    const char *cb = idstr ? strstr(idstr, "_cb") : NULL;
    if (!cb || cb[3] < '0' || cb[3] > '9') FAIL("missing array bank");
    char *end;
    unsigned long bank = strtoul(cb + 3, &end, 10);
    if (*end != '_' || bank < 3 || bank > 16) FAIL("invalid array bank");
    const char *first = end + 1;
    unsigned long word = strtoul(first, &end, 16);
    if (end == first || strspn(first, "0123456789abcdefABCDEF") != (size_t)(end - first) ||
        strcmp(end, texture ? "" : "Smplr") || word > 0x3ffe - 2u * (count - 1))
        FAIL("invalid handle offset in %s", idstr);
    for (int e = 0; e < count; e++) {
        r = &o->b[o->nb++];
        r->kind = texture ? NVN_RB_TEXU : NVN_RB_SAMPU;
        r->aid = (uint16_t)(aid + e);
        r->reg = (uint16_t)(bank - 3);
        r->off = (uint16_t)(word * 4 + e * 8);
        if (texture) dummy_kind(element, &r->dtt, &r->dpf);
    }
    continue;
}
