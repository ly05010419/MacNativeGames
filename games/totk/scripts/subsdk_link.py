"""Ordered v143 STT_OBJECT bindings for the private startup service."""
import struct
from pathlib import Path
from mod_exefs import ModError, Nso
import subsdk_layout as layout
from subsdk_discovery import require

LITERAL, FUNCTION, DEPEND = 0x100, 0x200, 0x400
GAME_FUNCTION=0xaff
ENV = 1 << 28
SCALARS = 1 << 27
PORT = 1 << 26
TEXT_MASK = PORT-1
PEER = 0x7400000000
EXT = 1 << 30
HEAP = 1 << 20
FOOTER = struct.Struct('<IIQ')
BIND = struct.Struct('<4I')
EXTRA = (
    b'free', b'calloc', b'realloc', b'aligned_alloc', b'posix_memalign',
    b'_ZN2nn2os15AllocateTlsSlotEPNS0_7TlsSlotEPFvmE',
    b'_ZN2nn2os11FreeTlsSlotENS0_7TlsSlotE',
    b'_ZN2nn2os11GetTlsValueENS0_7TlsSlotE',
    b'_ZN2nn2os11SetTlsValueENS0_7TlsSlotEm',
    b'_ZN2nn2os13GetSystemTickEv', b'_ZN2nn2os22GetSystemTickFrequencyEv',
    b'_ZN2nn2os11SleepThreadENS_8TimeSpanE', b'_ZN2nn2os11YieldThreadEv',
    b'strnlen', b'strcpy', b'strncpy', b'strcat', b'strncat', b'strstr', b'exl_write_module',
    b'strpbrk', b'strspn', b'strcspn', b'memccpy', b'strcasecmp', b'strncasecmp',
)
SDK_FILE=Path(__file__).resolve().parents[1]/'runtime/subsdk_sdk.def'
SDK=tuple(line[8:-1] for line in SDK_FILE.read_bytes().splitlines())
EXTRA+=SDK
ALIASES = {b'_Znwm':4,b'_Znam':4,b'_ZdlPv':13,b'_ZdaPv':13,
           b'_ZdlPvm':13,b'_ZdaPvm':13,
           b'_ZN2nn2os18SdkAllocateTlsSlotEPNS0_7TlsSlotEPFvmE':18,
           b'_ZN2nn2os20GetSystemTickOrderedEv':22}


def exported(raw,kind=1):
    nso = Nso(raw)
    image = nso.image()
    ro,rw = (s.address for s in nso.segments[1:])
    strings,strlen,symbols,size = struct.unpack_from('<4I',raw,0x90)
    if not size:
        # Some homebrew linkers leave NSO dynamic extents blank.
        mod = struct.unpack_from('<I',image,4)[0]
        if image[mod:mod+4]!=b'MOD0':
            return
        dyn = mod+struct.unpack_from('<i',image,mod+4)[0]
        tags = {}
        for off in range(dyn,min(dyn+4096,len(image)-15),16):
            tag,val = struct.unpack_from('<QQ',image,off)
            if not tag:
                break
            tags[tag]=val
        if not {4,5,6,10}<=tags.keys() or tags[4]+8>len(image):
            return
        strings,strlen,symbols=tags[5]-ro,tags[10],tags[6]-ro
        size=24*struct.unpack_from('<I',image,tags[4]+4)[0]
    require(0<=strings<=rw-ro-strlen and 0<=symbols<=rw-ro-size and not size%24,
            'invalid dynamic export ranges')
    for at in range(ro+symbols,ro+symbols+size,24):
        name,info,vis,sec,addr,n = struct.unpack_from('<IBBHQQ',image,at)
        if name>=strlen:
            continue
        if not kind:
            if sec or not name:
                continue
            addr=n=0
        elif info not in (0x10+kind,0x20+kind) or vis&3 not in (0,3) or not sec or not n:
            continue
        elif kind==1 and not rw<=addr<=len(image)-n:
            continue
        elif kind==2 and (addr+n>nso.segments[0].size or (addr|n)&3):
            continue
        start = ro+strings+name
        end = image.find(b'\0',start,ro+strings+strlen)
        if end>start:
            yield bytes(image[start:end]),addr,bytes(image[addr:addr+n])


def module_id(name):
    if name in ('main','sdk','subsdk0'):
        return {'main':12,'sdk':11,'subsdk0':10}[name]
    require(isinstance(name,str) and name in [f'subsdk{i}' for i in range(1,10)],'unknown module')
    return int(name[-1])


def declarations(cfg,slot):
    entries=cfg.get('writes',{}).get(slot,[])
    require(isinstance(entries,list),'writes must be a list')
    result=[]
    for item in entries:
        require(isinstance(item,dict) and set(item)=={'module','offset','hex'},'invalid module edit')
        owner=module_id(item['module'])
        offset=item['offset']
        if isinstance(offset,str):
            offset=int(offset,0)
        require(type(offset) is int and 0<=offset<2**32 and isinstance(item['hex'],str),
                'invalid module offset or bytes')
        data=bytes.fromhex(item['hex'])
        require(data and len(data)+offset<=2**32,'invalid module write length')
        result.append((owner,offset,data))
    return result


def check_input(raw):
    require(256<=len(raw)<=8*1024*1024,'invalid NSO size')
    for off in (16,32,48):
        addr,n=struct.unpack_from('<II',raw,off+4)
        require(addr+n<=0x200000,'plugin segment too large')
    require(struct.unpack_from('<I',raw,60)[0]<=0x200000,'plugin BSS too large')


def dependencies(paths,cfg):
    providers,uses={},{}
    for name,path in paths.items():
        raw=path.read_bytes()
        uses[name]=set()
        try:
            check_input(raw)
            offered={sym for kind in (1,2) for sym,_,_ in exported(raw,kind)}
            uses[name]={sym for sym,_,_ in exported(raw,0)}
        except (ModError,ValueError,struct.error):
            # Discovery below records this slot's rejection without losing its peers.
            continue
        for sym in offered:
            providers.setdefault(sym,[]).append(name)
    deps={}
    for name,imports in uses.items():
        targets={f'subsdk{owner}' for owner,_,_ in declarations(cfg,name) if owner<10}
        targets.discard(name)
        for sym in imports:
            found=providers.get(sym,[])
            if len(found)==1 and found[0]!=name:
                targets.add(found[0])
        deps[name]=targets
    return deps


class Linker:
    def __init__(self,folder=None):
        self.symbols = {}
        self.values = {}
        self.slot = 0
        self.cfg={}
        self.provider=False
        self.functions={}
        self.forward={}
        self.peers={}
        self.parents={}
        self.images={}
        self.extra=[]
        self.required=[]
        self.folder = Path(folder) if folder else None
        self.loaded = False
        self.game_exports=None
        self.edits = {}

    def declare(self,group,paths):
        # Resolve forward function relocations before any constructor runs.
        for name in group:
            raw=paths[name].read_bytes()
            check_input(raw)
            self.publish(int(name[-1]),exported(raw))
            for symbol,addr,body in exported(raw,2):
                self.functions.setdefault(symbol,(int(name[-1]),addr,body))

    def begin(self,name,raw):
        check_input(raw)
        self.slot=int(name[-1])
        nso=Nso(raw)
        self.images[self.slot]=(nso.image(),nso.segments[0].size)
        self.extra=declarations(self.cfg,name)
        self.required=[module_id(s) for s in self.cfg.get('requires',{}).get(name,[])]
        self.provider=bool(self.extra or self.required or any(exported(raw)) or any(exported(raw,2)))

    def target(self,owner,main):
        if owner==12:
            return main,layout.current().text
        if owner in (10,11) and owner not in self.images and self.folder:
            nso=Nso((self.folder/('sdk' if owner==11 else 'subsdk0')).read_bytes())
            self.images[owner]=nso.image(),nso.segments[0].size
        require(owner in self.images,'module not loaded before writer')
        return self.images[owner]

    def game_import(self,name):
        # Match the title's own imports with actual executable SDK definitions.
        # Never search host libraries by a plugin-provided name.
        if not self.folder or not name.startswith((b'_ZN2nn2os',b'_ZN2nn3hid',b'_ZN2nn2oe',
                b'_ZN2nn4time',b'_ZN2nn4util',b'_ZN2nn2fs',b'_ZN2nn3aoc')):
            return False
        if self.game_exports is None:
            if not all((self.folder/n).is_file() for n in ('main','sdk')):
                return False
            imports={n for n,_,_ in exported((self.folder/'main').read_bytes(),0)}
            self.game_exports={n for n,_,_ in exported((self.folder/'sdk').read_bytes(),2) if n in imports}
        return name in self.game_exports

    def game_function(self,image,name,bindings):
        require(0<len(name)<256 and self.game_import(name),'unsupported game import')
        for (owner,off,n),shadow in bindings.items():
            if owner==GAME_FUNCTION and image[off:off+len(name)+1]==name+b'\0':
                return shadow
        image.extend(bytes(-len(image)%8))
        shadow=len(image)
        image.extend(struct.pack('<I',0xd4200000)+name+b'\0')
        bindings[GAME_FUNCTION,shadow+4,4]=shadow
        return shadow

    def function(self,image,name,bindings):
        require(name in self.functions,f'unresolved plugin function {name!r}')
        owner,offset,body=self.functions[name]
        # The binding is a relocation token. Actual code comes from the provider.
        stub=struct.pack('<I',0xd4200000)
        key=FUNCTION|owner,offset,len(stub)
        if key not in bindings:
            image.extend(bytes(-len(image)%16))
            bindings[key]=len(image)
            image.extend(stub)
        return bindings[key]

    def publish(self,owner,items):
        for name,offset,data in items:
            key = owner,offset,len(data)
            self.symbols.setdefault(name,key)
            self.values.setdefault(key,data)

    def bind(self,image,symbol,bindings):
        if not self.loaded and self.folder:
            for owner,name in ((10,'subsdk0'),(11,'sdk')):
                path=self.folder/name
                if path.is_file():
                    self.publish(owner,exported(path.read_bytes()))
            self.loaded=True
        require(symbol in self.symbols,f'unavailable plugin import {symbol!r}')
        key=self.symbols[symbol]
        if key not in bindings:
            owner,off,n=key
            for other,addr,length in bindings:
                require(owner!=other or off+n<=addr or off>=addr+length,'aliased data imports')
            image.extend(bytes((off-len(image))%16))
            bindings[key]=len(image)
            data=bytearray(self.values[key])
            for addr,(writer,value) in self.edits.get(owner,{}).items():
                if off<=addr<off+n:
                    data[addr-off]=value
                    if writer not in self.required:
                        self.required.append(writer)
            image.extend(data)
        return bindings[key]

    def finish(self,image,bindings):
        rows=list(bindings.items())
        for owner,off,data in self.extra:
            rows.append(((owner|LITERAL,off,len(data)),len(image)))
            image.extend(data)
        for owner in self.required:
            rows.append(((owner|DEPEND,0,1),len(image)))
            image.extend(bytes(1))
        image.extend(bytes(-len(image)%16))
        for (owner,off,n),shadow in rows:
            image.extend(BIND.pack(owner,off,shadow,n))
        image.extend(FOOTER.pack(self.slot,len(rows),0))
        require(len(image)<=0x200000,'linked image too large')

    def environment(self,payload):
        size,_,_,_,flags,_,_,_=struct.unpack_from('<8I',payload)
        if not flags&EXT:
            return payload
        slot,count,_=FOOTER.unpack_from(payload,32+size-16)
        wanted=set()
        for k in range(count):
            name,_,_,_=BIND.unpack_from(payload,32+size-32-16*k)
            owner=name&255
            if owner in self.peers and owner!=slot:
                wanted.add(owner)
        if not wanted:
            return payload
        pending=list(wanted)
        while pending:
            for parent in self.parents.get(pending.pop(),()):
                if parent in self.peers and parent not in wanted and parent!=slot:
                    wanted.add(parent)
                    pending.append(parent)
        image=bytearray(payload)
        struct.pack_into('<I',image,16,flags|ENV)
        image.extend(struct.pack('<I',len(wanted)))
        for peer in sorted(wanted):
            text,rw,blob=self.peers[peer]
            image.extend(struct.pack('<4I',peer,text,rw,len(blob)))
            # Materialize forward aliases only when the target is mapped.
            # In a three-way cycle the middle job may lack the third peer.
            aliases=self.forward.get(peer,())
            if aliases:
                blob=bytearray(blob)
                for off,token,owner,addr in aliases:
                    if (owner==slot or owner in wanted) and struct.unpack_from('<Q',blob,off)[0]==token:
                        struct.pack_into('<Q',blob,off,PEER+(owner<<24)+addr)
            image.extend(blob)
        return bytes(image)

    def commit(self,raw,plan):
        from subsdk_runtime import result_offset
        payload,result=plan['service']
        size,_,_,_,text,rw,_,_=struct.unpack_from('<8I',payload)
        state=result[result_offset(result):]
        local=list(exported(raw))
        self.parents[self.slot]=set()
        if text&ENV:
            at=32+size+8*struct.unpack_from('<I',payload,12)[0]
            count=struct.unpack_from('<I',payload,at)[0]
            at+=4
            for _ in range(count):
                peer,_,_,length=struct.unpack_from('<4I',payload,at)
                self.parents[self.slot].add(peer)
                at+=16+length
        self.peers[self.slot]=(text,rw,bytearray(payload[32:32+rw]+state))
        # Forward function pointers initially use an inert local token.
        # Resolve them in snapshots once their owner joins the environment.
        if text & EXT:
            blob=self.peers[self.slot][2]
            count=FOOTER.unpack_from(payload,32+size-16)[1]
            forward={}
            for k in range(count):
                owner,addr,shadow,n=BIND.unpack_from(payload,32+size-32-16*k)
                target=owner&255
                if target>=10 or target in self.peers or owner&(LITERAL|DEPEND):
                    continue
                if not owner&FUNCTION:
                    require(state[shadow-rw:shadow-rw+n]==payload[32+shadow:32+shadow+n],
                            'write to uninitialized cyclic data')
                forward[0x7200000000+shadow]=(target,addr)
                self.parents[self.slot].add(target)
            if forward:
                for off in range(rw,len(blob),8):
                    word=struct.unpack_from('<Q',blob,off)[0]
                    if word in forward:
                        self.forward.setdefault(self.slot,[]).append((off,word,*forward[word]))
        mutations=set()
        for k in range(struct.unpack_from('<I',result)[0]):
            pos,lo,tag,hi=struct.unpack_from('<4I',result,4+16*k)
            if tag!=8:
                continue
            owner,addr=pos>>24,pos&0xffffff
            require(owner in self.parents[self.slot],'unexpected provider state')
            _,start,blob=self.peers[owner]
            require(start<=addr<=len(blob)-8 and not addr%8,'provider update bounds')
            struct.pack_into('<II',blob,addr,lo,hi)
            mutations.add(owner)
        for owner in mutations:
            self.parents[owner].add(self.slot)
            for key in self.values:
                if key[0]==owner:
                    _,addr,n=key
                    self.values[key]=bytes(self.peers[owner][2][addr:addr+n])
        updates={}
        if text & EXT:
            slot,count,_=FOOTER.unpack_from(payload,32+size-16)
            require(slot==self.slot,'link order changed')
            for i in range(count):
                owner,addr,shadow,n=BIND.unpack_from(payload,32+size-16*(count+1-i))
                if owner>=LITERAL or owner in self.parents[self.slot]:
                    continue
                updates[owner,addr,n]=state[shadow-rw:shadow-rw+n]
        for name,addr,body in exported(raw,2):
            self.functions.setdefault(name,(self.slot,addr,body))
        extent=len(self.images[self.slot][0]) if self.slot in self.images else size
        self.images[self.slot]=(payload[32:32+rw]+state[:extent-rw],text&TEXT_MASK)
        for owner,addr,n in updates:
            # The new state already includes all earlier raw edits on this object.
            changed=self.edits.get(owner,{})
            for pos in list(changed):
                if addr<=pos<addr+n:
                    del changed[pos]
        for w in plan.get('module_writes',()):
            if w['owner'] in self.peers:
                peer=w['owner']
                buf=self.peers[peer][2]
                if peer!=self.slot:
                    self.parents[peer].add(self.slot)
                for i in range(4):
                    if w['mask']&(1<<i):
                        buf[w['site']+i]=(w['word']>>(8*i))&255
            changes=self.edits.setdefault(w['owner'],{})
            for i in range(4):
                if w['mask'] & (1<<i):
                    changes[w['site']+i]=self.slot,(w['word']>>(8*i))&255
        self.values.update(updates)
        for name,addr,data in local:
            key=self.slot,addr,len(data)
            self.symbols.setdefault(name,key)
            self.values[key]=bytes(state[addr-rw:addr-rw+len(data)])
