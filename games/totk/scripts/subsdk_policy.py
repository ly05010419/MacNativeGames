"""Order a trusted ExeFS set. Priority selects a whole plugin, never half a hook."""
import subsdk_layout as layout
import hashlib
import json
from subsdk_discovery import require


def load(folder, target=None):
    path=folder/'subsdk.json'
    if not path.exists():
        return {},None
    raw=path.read_bytes()
    cfg=json.loads(raw)
    require(isinstance(cfg,dict) and not set(cfg)-{'order','priority','requires','writes','chain','direct_chain','patch_priority','targets'},
            'unknown subsdk.json setting')
    require(type(cfg.get("chain",True)) is bool,"chain must be boolean")
    targets=cfg.get('targets',{})
    require(isinstance(targets,dict) and all(
        isinstance(digest,str) and len(digest)==64 and set(digest)<=set('0123456789abcdef')
        and isinstance(build,str) and build in layout.VERSIONS
        for digest,build in targets.items()),'targets needs SHA256 to main build ID bindings')
    sites=cfg.get('direct_chain',[])
    require(isinstance(sites,list) and all(type(x) is int and 0<=x<(target or layout.current()).text and x%4==0
            for x in sites),'direct_chain needs aligned integer main offsets')
    priorities=cfg.get('patch_priority',{})
    require(isinstance(priorities,dict) and all(type(v) is int for v in priorities.values()),
            'invalid patch_priority')
    return cfg,hashlib.sha256(raw).hexdigest()


def order(names,cfg,implicit=None):
    preferred=cfg.get('order',[])
    priority=cfg.get('priority',{})
    deps=cfg.get('requires',{})
    writes=cfg.get('writes',{})
    require(isinstance(preferred,list) and all(isinstance(n,str) for n in preferred)
            and len(set(preferred))==len(preferred),'invalid order')
    require(all(isinstance(x,dict) for x in (priority,deps,writes)) and
            all(type(v) is int for v in priority.values()),'invalid subsdk settings')
    require((set(preferred)|set(priority)|set(deps)|set(writes))<=set(names),'unknown plugin slot')
    require(all(isinstance(v,list) and all(isinstance(i,str) and i in names for i in v)
                for v in deps.values()),'invalid plugin dependency')
    pending=preferred+sorted(set(names)-set(preferred))
    return [s for group in components(pending,cfg,implicit) for s in group]


def components(names,cfg,implicit=None):
    # At most nine slots. Mutual reachability gives a stable SCC partition.
    reach={n:{n}|set(cfg.get('requires',{}).get(n,()))|set((implicit or {}).get(n,()))
           for n in names}
    require(all(v<=reach.keys() for v in reach.values()),'missing dependency')
    for k in names:
        for v in reach.values():
            if k in v:
                v.update(reach[k])
    pending=list(names)
    while pending:
        for n in pending:
            group=[s for s in pending if s in reach[n] and n in reach[s]]
            if reach[n].intersection(pending)==set(group):
                yield group
                pending=[s for s in pending if s not in group]
                break


def configure(plan,cfg):
    plan['chainable']=cfg.get('chain',True)
    plan['direct_chain']=set(cfg.get('direct_chain',()))


def chains(items):
    candidates={}
    for name,plan in items:
        if plan.get('chainable'):
            for site,_,original in plan['hooks']:
                kind='inline'
                if plan.get('direct'):
                    if site not in plan.get('direct_chain',()):
                        continue
                    kind='b' if site in plan.get('jumps',()) else 'bl'
                candidates.setdefault(site,[]).append((name,(original,kind)))
    return {site:[name for name,_ in members] for site,members in candidates.items()
            if len(members)>1 and len({o for _,o in members})==1}


def resolve(items,priority):
    """Find a lower-priority job to remove. Re-discover after each removal."""
    writes,checks={},{}
    for slot,plan in items:
        for s in [h[0] for h in plan['hooks']]+[w['site'] for w in plan.get('writes',())]:
            writes.setdefault((12,s),set()).add(slot)
        for b in plan.get('module_writes',()):
            writes.setdefault((b['owner'],b['site']),set()).add(slot)
        for addr,_ in plan['checks']:
            checks.setdefault((12,addr),set()).add(slot)
    shared=chains(items)
    conflicts=[]
    for (owner,site),writers in writes.items():
        users=writers|checks.get((owner,site),set())
        if owner==12 and site in shared and users==writers==set(shared[site]):
            continue
        if len(users)>1:
            ranked=sorted(users,key=lambda n:(-priority.get(n,0),n))
            module={10:'subsdk0',11:'sdk',12:'main'}.get(owner,f'subsdk{owner}')
            conflicts.append((priority.get(ranked[0],0),ranked,f'{module}+{site:#x}'))
    if not conflicts:
        return None
    top,ranked,location=max(conflicts)
    reason=f'{ranked[0]} conflicts with {ranked[1]} at {location}'
    require(top!=priority.get(ranked[1],0),reason+' (equal priority)')
    return ranked[1],reason+f' (winner {ranked[0]})'

def patch_conflicts(plugins,patches,priority):
    """Rank complete patch files against native slots. Never splice a partial instruction."""
    require(set(priority)<=patches.keys(),'unknown patch_priority file')
    spans={p['slot']:[(a,a+4) for a in p['protected_sites']] for p in plugins}
    ranks={p['slot']:p['priority'] for p in plugins}
    for name,records in patches.items():
        spans[name]=[(a,a+len(data)) for a,data in records]
        ranks[name]=priority.get(name,0)
    winners=[]
    losers={}
    for name in sorted(spans,key=lambda n:(-ranks[n],n)):
        for other in winners:
            if name not in patches and other not in patches:
                continue
            if not any(a<d and c<b for a,b in spans[name] for c,d in spans[other]):
                continue
            require(ranks[name]!=ranks[other] and
                    all(n in priority for n in (name,other) if n in patches),
                    f'unresolved patch conflict: {name} / {other}')
            losers[name]=f'conflict with higher priority {other}'
            break
        else:
            winners.append(name)
    return losers
