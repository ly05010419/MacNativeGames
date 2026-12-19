#pragma once

/* v65536 forward lighting reads 27 coefficients from each of eight
   112-byte probes (fp_s1). The optional fp_s3 loop reads an 80-byte
   light record. Track the translator's SSA byte offsets until the uint
   index conversion. Packed loads require only 4-byte alignment.
   Group only complete, equally indexed runs of
   adjacent loads within one straight-line block. Leave the original scalar
   math, control flow, storage bindings and widths (including the tail) intact.
   Bail out on unknown translator output. */
static NSString *splr_probe_loads(NSString *src) {
    if (![src containsString:@"fragment "] || ![src containsString:@" * 112;"] ||
        ![src containsString:@"fp_s1)._m0[int("]) return nil;
    NSMutableArray<NSString *> *lines = [[src componentsSeparatedByString:@"\n"] mutableCopy];
    enum { MAX_ID = 16384, PROBES = 8, LIGHT = PROBES };
    typedef struct { uint16_t record, offset; bool shifted; } Address;
    NSMutableData *table = [NSMutableData dataWithLength:MAX_ID * sizeof(Address)];
    Address *addr = table.mutableBytes;
    if (!addr) return nil;
    unsigned count = 0, region = 0;
    unsigned ids[PROBES+1] = {0}, scope[PROBES+1][7] = {0};
    uint32_t mask[PROBES+1] = {0};
    for (NSUInteger i = 0; i < lines.count; ++i) {
        const char *p = lines[i].UTF8String;
        if (!p) return nil;
        unsigned a, b, c;
        int end = 0;
        if (strpbrk(p, "{}")) ++region;
        if (sscanf(p, " int _%u = as_type<int>(_%u) * %u;%n", &a,&b,&c,&end) == 3 && end && !p[end]) {
            if (c != 112 && c != 80) continue;
            if (!a || a >= MAX_ID || (c == 112 ? count == PROBES : ids[LIGHT] != 0)) return nil;
            unsigned j = c == 112 ? count++ : LIGHT;
            ids[j] = a;
            addr[a] = (Address){j+1,0,false};
        } else if (sscanf(p, " int _%u = _%u + %u;%n", &a,&b,&c,&end) == 3 && end && !p[end]) {
            if (a < MAX_ID && b < MAX_ID && addr[b].record && !addr[b].shifted && c <= 120u-addr[b].offset)
                addr[a] = (Address){addr[b].record,addr[b].offset+c,false};
        } else if (sscanf(p, " uint _%u = uint(int(uint(_%u) >> uint(2)));%n", &a,&b,&end) == 2 && end && !p[end]) {
            if (a < MAX_ID && b < MAX_ID && addr[b].record && !addr[b].shifted)
                addr[a] = (Address){addr[b].record,addr[b].offset,true};
        } else if (strstr(p,"fp_s1)._m0[int(") || strstr(p,"fp_s3)._m0[int(")) {
            if (sscanf(p, " float _%u = as_type<float>((*spvDescriptorSet0.fp_s%u)._m0[int(_%u)]);%n",
                       &a,&c,&b,&end) != 3 || !end || p[end] || b >= MAX_ID || !addr[b].shifted) return nil;
            unsigned j = addr[b].record-1, off = addr[b].offset;
            bool light = j == LIGHT;
            if (c != (light ? 3 : 1) || off%4) return nil;
            if (light && off == 16) continue; // scalar header, no adjoining loads
            unsigned start = light ? 32 : 16;
            if (off < start || off > (light ? 92 : 120)) return nil;
            unsigned k = (off-start)/4, block = k/4, width = block == 6 ? 3 : 4;
            if (mask[j] & (1u<<k)) return nil;
            NSString *load = @"";
            if (!(mask[j] & (15u<<(4*block)))) {
                scope[j][block] = region;
                // Both strides and field offsets are multiples of four.
                // Convert the record base to words once, so each load has
                // a constant displacement within the same complete record.
                load = [NSString stringWithFormat:@"    uint%u probe%u_%u = uint%u(*reinterpret_cast<const device packed_uint%u*>((*spvDescriptorSet0.fp_s%u)._m0 + (uint(_%u) >> 2) + %uu));\n",
                        width,j,block,width,width,c,ids[j],start/4+4*block];
            } else if (scope[j][block] != region) return nil;
            lines[i] = [NSString stringWithFormat:@"%@    float _%u = as_type<float>(probe%u_%u.%c);",load,a,j,block,"xyzw"[k%4]];
            mask[j] |= 1u<<k;
        }
    }
    for (unsigned j = 0; j < PROBES; ++j) if (mask[j] != (1u<<27)-1) return nil;
    if (ids[LIGHT] && mask[LIGHT] != 0xffff) return nil;
    return [lines componentsJoinedByString:@"\n"];
}
