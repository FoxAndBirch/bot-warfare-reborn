"""Reviewed optional-diagnostic staging only. No source, build or runtime mutation.

stage(src, dest, selection='all', catalog=None) returns Result(tree, manifest).
all returns src untouched and creates no dest. minimal/list modes validate the
complete catalog and source before creating a fresh destination. Callers wire
the existing packing/checking pipeline separately. This module never runs it.
"""
from pathlib import Path,PurePosixPath
import hashlib,json,re

SCHEMA='diagnostic-catalog-v1'
REPLACEABLE=frozenset(('maps/mp/bots/_bot_weapondata.gsc',))
MARKER='PRIVATE_DIAGNOSTIC_PARTITION_UNEXPECTED_ENTRY'
class Refuse(ValueError):pass
class Result:
    def __init__(self,tree,manifest):self.tree=tree;self.manifest=manifest
def sha(b):return hashlib.sha256(b).hexdigest()
def need(v,why):
    if not v:raise Refuse(why)
def _path(s):
    need(isinstance(s,str) and s and '\\' not in s and ':' not in s,'unsafe catalog path')
    p=PurePosixPath(s)
    need(not p.is_absolute() and all(x not in ('','..','.') for x in s.split('/')) and str(p)==s,'unsafe catalog path')
    need(s.endswith('.gsc') and s.lower() not in REPLACEABLE,'protected/non-GSC catalog member')
    return s
def _mask(b):
    out=bytearray(b);i=0
    while i<len(b):
        if b[i:i+2]==b'//':
            j=b.find(b'\n',i);end=len(b) if j<0 else j
        elif b[i:i+2]==b'/*':
            j=b.find(b'*/',i+2);need(j>=0,'unterminated source comment');end=j+2
        elif b[i:i+1]==b'"':
            end=i+1
            while end<len(b):
                if b[end:end+1]==b'\\':end+=2;continue
                if b[end:end+1]==b'"':end+=1;break
                end+=1
            need(end<=len(b) and b[end-1:end]==b'"','unterminated source string')
        else:i+=1;continue
        for k in range(i,end):
            if out[k] not in (10,13):out[k]=32
        i=end
    return bytes(out)
def functions(b):
    """Small lexical index; not a GSC compiler or semantic inference engine."""
    m=_mask(b);out={}
    for h in re.finditer(rb'(?m)^([A-Za-z_]\w*)\s*\([^;{}]*?\)\s*\{',m):
        start=h.start();i=h.end();depth=1
        while depth:
            need(i<len(m),'unbalanced source function')
            if m[i]==123:depth+=1
            elif m[i]==125:depth-=1
            i+=1
        name=h[1].decode();need(name not in out,'duplicate source function '+name)
        out[name]=(start,i,b[start:i])
    return out
def _snapshot(src):
    need(src.is_dir() and not src.is_symlink(),'source root missing/symlink')
    out={}
    for p in sorted(src.rglob('*')):
        need(not p.is_symlink(),'source symlink')
        if p.is_file():
            rel=p.relative_to(src).as_posix();need(p.resolve().is_relative_to(src.resolve()),'source escape')
            out[rel]=p.read_bytes()
    need(out,'empty source tree')
    return out
def _catalog(path):
    raw=Path(path).read_bytes();need(len(raw)<=1024*1024,'catalog too large')
    def unique(pairs):
        d={}
        for k,v in pairs:need(k not in d,'duplicate catalog key');d[k]=v
        return d
    c=json.loads(raw,object_pairs_hook=unique)
    need(c.get('schema')==SCHEMA and isinstance(c.get('groups'),dict) and c['groups'],'catalog schema')
    need(isinstance(c.get('entries'),list) and c['entries'],'catalog entries')
    ids=set();names=set()
    for g,v in c['groups'].items():
        need(bool(re.fullmatch(r'[a-z][a-z0-9_]*',g)) and g not in ('all','minimal'),'group name')
        need(isinstance(v,dict) and isinstance(v.get('flags'),list) and v['flags'],'group flags')
        need(all(isinstance(f,str) and re.fullmatch(r'bots_[a-z0-9_]+',f) for f in v['flags']),'group flag')
    for e in c['entries']:
        need(isinstance(e,dict) and e.get('group') in c['groups'],'entry group')
        p=_path(e['path']);name=e['function'];need(re.fullmatch(r'[A-Za-z_]\w*',name) is not None,'function name')
        need((p,name) not in names,'overlapping/duplicate function entry');names.add((p,name))
        need(e['id'] not in ids,'duplicate entry id');ids.add(e['id'])
        need(type(e['function_bytes']) is int and e['function_bytes']>0,'function length')
        for key in ['function_sha256','signature_sha256']:
            need(bool(re.fullmatch(r'[0-9a-f]{64}',e[key])),'entry digest')
        end=0
        for f in e['fragments']:
            a,b=f['start'],f['end'];need(type(a) is int and type(b) is int and end<=a<b<=e['function_bytes'],'overlapping/out-of-bounds fragment')
            need(isinstance(f['replacement'],str) and '\r' not in f['replacement'],'replacement must use logical LF lines')
            need(bool(re.fullmatch(r'[0-9a-f]{64}',f['sha256'])),'fragment digest');end=b
        # Protected ranges must cover exactly the complement, not merely claim it.
        want=[];pos=0
        for f in e['fragments']:
            if pos<f['start']:want.append((pos,f['start']))
            pos=f['end']
        if pos<e['function_bytes']:want.append((pos,e['function_bytes']))
        need([(x['start'],x['end']) for x in e['protected_ranges']]==want,'protected ranges incomplete/overlapping')
        need(all(re.fullmatch(r'[0-9a-f]{64}',x['sha256']) for x in e['protected_ranges']),'protected digest')
    return c,sha(raw)
def _selection(value,groups):
    need(isinstance(value,str),'selection must be explicit text')
    if value=='all':return 'all',set(groups)
    if value=='minimal':return 'minimal',set()
    parts=value.split(',');need(all(parts) and len(parts)==len(set(parts)),'empty/duplicate selection')
    need(all(x in groups for x in parts),'unknown diagnostic selection')
    return 'selected',set(parts)
def _pad(old,text):
    endings=re.findall(rb'\r\n|\n|\r',old)
    need(old and old[-1:] in (b'\n',b'\r'),'fragment must end at newline boundary')
    lines=text.encode('utf8').split(b'\n') if text else []
    if lines and lines[-1]==b'':lines.pop()
    need(len(lines)<=len(endings),'replacement exceeds reviewed line capacity')
    return b''.join((lines[i] if i<len(lines) else b'')+nl for i,nl in enumerate(endings))
def _core_hashes(data):
    out={};seen=set()
    for n,b in sorted(data.items()):
        key=str(PurePosixPath(n.replace('\\','/'))).lower()
        need(key not in seen,'normalized source member collision')
        seen.add(key)
        if key not in REPLACEABLE:out[n]=sha(b)
    return out
def stage(src,dest=None,*,selection='all',catalog=None):
    src=Path(src).resolve();catalog=Path(catalog) if catalog is not None else Path(__file__).with_name('diagnostics-v1.json')
    c,csha=_catalog(catalog);mode,keep=_selection(selection,c['groups']);data=_snapshot(src);source_hashes=_core_hashes(data)
    base=dict(schema='diagnostic-selection-v1',mode=mode,catalog_sha256=csha,requested_groups=sorted(keep),resolved_groups=sorted(keep),
              protected_policy=c['protected_policy'],replaceable_members=sorted(REPLACEABLE),unreviewed_policy='retain unchanged; no inferred removal',
              core_source_hashes=source_hashes,source_identity_sha256=sha(json.dumps(source_hashes,sort_keys=True,separators=(',',':')).encode()))
    if mode=='all':
        # No catalog source rewrite/attestation, no copied tree and no embedded file.
        base.update(legacy_all_bypass=True,embed_manifest=False,catalog_scopes_validated=False,available_groups=None,omitted_groups=[],required_zero_flags={},core_generated_hashes=source_hashes,scopes=[])
        return Result(src,base)
    need(dest is not None,'selected staging needs fresh destination')
    dest=Path(dest);need(not dest.exists() and not dest.is_symlink(),'destination exists/symlink')
    d=dest.resolve();need(not d.is_relative_to(src) and not src.is_relative_to(d),'source/destination overlap')
    need(dest.parent.is_dir() and not dest.parent.is_symlink(),'destination parent missing/symlink')
    indexes={};rewrites={};receipts=[]
    for e in c['entries']:
        path=e['path'];need(path in data,'catalog source missing '+path)
        if path not in indexes:indexes[path]=functions(data[path])
        need(e['function'] in indexes[path],'catalog function missing '+e['id'])
        start,end,raw=indexes[path][e['function']]
        need(len(raw)==e['function_bytes'] and sha(raw)==e['function_sha256'],'stale function '+e['id'])
        need(sha(raw.split(b'{',1)[0])==e['signature_sha256'],'stale signature '+e['id'])
        for p in e['protected_ranges']:need(sha(raw[p['start']:p['end']])==p['sha256'],'protected source drift '+e['id'])
        changed=raw;line_ranges=[]
        for f in reversed(e['fragments']):
            a,b=f['start'],f['end'];old=raw[a:b]
            need(a==0 or raw[a-1:a] in (b'\n',b'\r'),'fragment start is not a line boundary')
            need(sha(old)==f['sha256'],'stale fragment '+e['id'])
            replacement=_pad(old,f['replacement'])
            if e['group'] not in keep:
                changed=changed[:a]+replacement+changed[b:]
                line_ranges.append([raw[:a].count(b'\n')+1,raw[:b].count(b'\n')])
        need(re.findall(rb'\r\n|\n|\r',raw)==re.findall(rb'\r\n|\n|\r',changed),'line ending/count drift')
        if raw!=changed:rewrites.setdefault(path,[]).append((start,end,changed))
        receipts.append(dict(id=e['id'],group=e['group'],path=path,function=e['function'],selected=e['group'] in keep,source_sha256=sha(raw),generated_sha256=sha(changed),omission_line_ranges=sorted(line_ranges)))
    out=dict(data)
    for path,edits in rewrites.items():
        b=data[path];previous=len(b)+1
        for start,end,repl in sorted(edits,reverse=True):
            need(end<previous,'overlapping function rewrites');previous=start
            b=b[:start]+repl+b[end:]
        out[path]=b
    # All catalog/schema/source/refusal checks precede destination publication.
    dest.mkdir(exist_ok=False)
    for n,b in sorted(out.items()):
        p=dest/PurePosixPath(n);need(p.resolve().is_relative_to(d),'output path escape')
        p.parent.mkdir(parents=True,exist_ok=True)
        with p.open('xb') as f:f.write(b)
    need(all((dest/n).read_bytes()==b for n,b in out.items()),'staged readback differs')
    omitted=sorted(set(c['groups'])-keep)
    base.update(legacy_all_bypass=False,embed_manifest=True,catalog_scopes_validated=True,available_groups=sorted(keep),omitted_groups=omitted,
                required_zero_flags={f:'0' for g in omitted for f in c['groups'][g]['flags']},whole_console_forbidden=MARKER,
                core_generated_hashes=_core_hashes(out),scopes=receipts)
    return Result(d,base)
