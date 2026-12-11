"""Pure selected-package identity/channel guard, shared by build and lab callers.

Missing metadata means legacy UNKNOWN, never implicit full capability. Does not
enable dvars, modify an archive, bypass a profile or attest a loaded VM/physics.
"""
from pathlib import Path,PurePosixPath
import hashlib,io,json,math,os,tempfile,zipfile
MEMBER='diagnostics-selection.json'
VERSION='version.txt'
CATALOG_SHA='3c8899abbcc8ea7e7e21d1fa85ed300e422067b647d918b00f1aee806391f152'
TOOL_SHA='589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'
MUTABLE=frozenset(('maps/mp/bots/_bot_weapondata.gsc',))
MARKER='PRIVATE_DIAGNOSTIC_PARTITION_UNEXPECTED_ENTRY'
EVENT_GROUPS={'squad': 'squad', 'squadev': 'squad', 'grudgescan': 'grudge', 'grudgelead': 'grudge', 'grudgesocial': 'grudge', 'grudgeconsume': 'grudge', 'grudgeadmit': 'grudge', 'grudgerun': 'grudge', 'held': 'goal', 'cover': 'cover', 'predict': 'prediction', 'bank': 'nade_bank', 'aimblend': 'aim_reports', 'aimev': 'aim_reports', 'carrydie': 'objective_reports', 'contact': 'contact_reports', 'drcomp': 'drive_reports', 'drive': 'drive_reports', 'drlife': 'drive_reports', 'drrate': 'drive_reports', 'equipattack': 'equipment_reports', 'equipev': 'equipment_reports', 'equipopp': 'equipment_reports', 'gearev': 'equipment_reports', 'gearseen': 'equipment_reports', 'heat': 'heat_event_reports', 'hitafter': 'hurt_reports', 'hurt': 'hurt_reports', 'imsclock': 'belief_reports', 'imscontact': 'belief_reports', 'imscost': 'belief_reports', 'ksboard': 'streak_reports', 'kscov': 'streak_reports', 'ksev': 'streak_reports', 'kskit': 'streak_reports', 'ksworth': 'streak_reports', 'laptop': 'streak_reports', 'memcarry': 'memory_model_reports', 'memhunch': 'memory_model_reports', 'memnote': 'memory_model_reports', 'memrec': 'memory_model_reports', 'objev': 'objective_reports', 'objres': 'objective_reports', 'objscore': 'objective_reports', 'offer': 'intent_offer_reports', 'pickup': 'objective_reports', 'regain': 'renotice_reports', 'reload': 'reload_reports', 'reloadpress': 'reload_reports', 'snads': 'aim_reports', 'snscope': 'aim_reports', 'supplyev': 'supply_reports', 'tipmem': 'tip_memory_reports', 'vehicle': 'streak_reports', 'semi': 'recoil_reports', 'firstshot': 'recoil_reports', 'burst': 'recoil_reports', 'bone': 'aux_reports', 'stuck': 'aux_reports', 'stance': 'aux_reports', 'deathknow': 'aux_reports', 'frameuse': 'supply_reports', 'callfire': 'streak_reports', 'kscall': 'streak_reports', 'ksdial': 'streak_reports', 'seatflight': 'streak_reports', 'squadown': 'squad', 'dialcompany': 'squad', 'drygo': 'reload_reports', 'link': 'links_reports', 'letgo': 'links_reports', 'linkwalk': 'links_reports', 'nade': 'nade_path_reports', 'escapeown': 'escape_reports', 'escapehazard': 'escape_reports', 'choosetick': 'chooser_reports', 'chdone': 'chooser_reports', 'chhands': 'chooser_reports', 'chprio': 'chooser_reports', 'chpick': 'chooser_reports', 'sensecue': 'sensecue_reports', 'lostphase': 'lost_phase_reports', 'lethal': 'loadout_reports', 'kitchoice': 'loadout_reports', 'teambal': 'team_debug_reports', 'engine': 'engine_probe_reports', 'drpen': 'drive_reports', 'bombact': 'bomb_debug_reports', 'memroute': 'memory_model_reports', 'kcstate': 'conf_debug_reports', 'kcact': 'conf_debug_reports', 'ctfact': 'ctf_debug_reports', 'domdefend': 'dom_offer_debug_reports', 'capwork': 'dom_aftercap_debug_reports', 'caphold': 'dom_aftercap_debug_reports', 'capflow': 'dom_aftercap_debug_reports', 'dropsum': 'drops_probe_reports', 'playerfallcfg': 'drops_playerfall_probe_reports', 'smoke': 'smoke_debug_reports', 'hqstate': 'hq_debug_reports', 'hqact': 'hq_debug_reports', 'intentown': 'intent_debug_reports', 'pushwalk': 'memory_push_debug_reports', 'stancecfg': 'aux_reports', 'feetctrl': 'move_contract_debug_reports', 'notice': 'notice_debug_reports', 'sreact': 'senses_react_debug_reports', 'killcam': 'killcam_debug_reports', 'sldeath': 'look_ahead_debug_reports', 'stepear': 'senses_steps_debug_reports', 'steptip': 'senses_steps_debug_reports', 'smallact': 'small_debug_reports', 'cal': 'cal_probe_reports', 'navtransition': 'navtransition', 'navhop': 'navhop', 'navhopwalk': 'navhop', 'recoilfb': 'recoil_native_reports', 'recoilview': 'recoil_native_reports', 'recoilpace': 'recoil_native_reports'}
GROUP_FLAGS={'squad': ['bots_squad_debug'], 'grudge': ['bots_grudge_blind_debug'], 'goal': ['bots_goal_debug'], 'cover': ['bots_cover_debug'], 'prediction': ['bots_predict_debug'], 'nade_bank': ['bots_nade_safe_debug'], 'aim_reports': ['bots_aim_probe', 'bots_sniper_ads_probe', 'bots_aim_blend_probe'], 'equipment_reports': ['bots_equip_debug'], 'intent_offer_reports': ['bots_intent_offer_debug'], 'contact_reports': ['bots_contact_debug'], 'tip_memory_reports': ['bots_tipmem_debug'], 'memory_model_reports': ['bots_memory_debug'], 'objective_reports': ['bots_obj_debug'], 'reload_reports': ['bots_reflex_reload_debug'], 'renotice_reports': ['bots_renotice_debug'], 'supply_reports': ['bots_supply_debug'], 'hurt_reports': ['bots_senses_damage_debug'], 'streak_reports': ['bots_ks_debug', 'bots_ks_laptop_debug'], 'drive_reports': ['bots_drives_debug'], 'belief_reports': ['bots_belief_debug'], 'heat_event_reports': ['bots_heat_debug'], 'recoil_reports': ['bots_recoil_probe', 'bots_firstshot_debug', 'bots_burst_debug'], 'aux_reports': ['bots_aim_bone_debug', 'bots_move_stuck_debug', 'bots_stance_probe', 'bots_senses_witness_debug'], 'links_reports': ['bots_links_debug'], 'nade_path_reports': ['bots_nade_probe'], 'escape_reports': ['bots_escape_debug'], 'chooser_reports': ['bots_choose_debug'], 'sensecue_reports': ['bots_senses_cue_debug'], 'lost_phase_reports': ['bots_lost_debug'], 'loadout_reports': ['bots_loadout_debug', 'bots_meleecyc_debug'], 'name_arg_probe_reports': ['bots_name_arg_probe'], 'team_debug_reports': ['bots_team_debug'], 'engine_probe_reports': ['bots_engine_probe'], 'bomb_debug_reports': ['bots_bomb_debug'], 'conf_debug_reports': ['bots_conf_debug'], 'ctf_debug_reports': ['bots_ctf_debug'], 'dom_offer_debug_reports': ['bots_dom_offer_debug'], 'dom_aftercap_debug_reports': ['bots_dom_aftercap_debug'], 'drops_probe_reports': ['bots_drops_probe'], 'drops_playerfall_probe_reports': ['bots_drops_playerfall_probe'], 'smoke_debug_reports': ['bots_smoke_debug'], 'hq_debug_reports': ['bots_hq_debug'], 'intel_board_debug_reports': ['bots_intel_board_debug'], 'intent_debug_reports': ['bots_intent_debug'], 'path_debug_reports': ['bots_path_debug'], 'memory_push_debug_reports': ['bots_memory_push_debug'], 'move_contract_debug_reports': ['bots_move_contract_debug'], 'notice_debug_reports': ['bots_notice_debug'], 'senses_react_debug_reports': ['bots_senses_react_debug'], 'killcam_debug_reports': ['bots_killcam_debug'], 'look_ahead_debug_reports': ['bots_look_ahead_debug'], 'senses_steps_debug_reports': ['bots_senses_steps_debug'], 'small_debug_reports': ['bots_small_debug'], 'cal_probe_reports': ['bots_cal_probe'], 'navtransition': ['bots_nav_transition_debug'], 'navhop': ['bots_nav_hop_debug'], 'lean_probes': ['bots_rocket_flight_debug', 'bots_shotmark_debug', 'bots_path_density_probe', 'bots_block_debug', 'bots_squad_reason_debug', 'bots_move_nodestance_debug', 'bots_mood_debug', 'bots_main_debug'], 'recoil_native_reports': ['bots_recoil_feedback_debug', 'bots_recoil_pacing_debug']}
def sha(b):return hashlib.sha256(b).hexdigest()
def need(ok,why):
    if not ok:raise ValueError('diagnostics: '+why)
def encoded(x):return (json.dumps(x,sort_keys=True,indent=2)+'\n').encode('utf-8')
def unique(pairs):
    out={}
    for k,v in pairs:need(k not in out,'duplicate metadata key');out[k]=v
    return out
def key(n):
    need(isinstance(n,str) and n and '\0' not in n,'bad member path')
    s=n.replace('\\','/');p=PurePosixPath(s)
    need(not p.is_absolute() and ':' not in s and all(v not in ('','.','..') for v in s.split('/')),'unsafe member path')
    return s.lower()
def catalog():
    path=Path(__file__).with_name('diagnostics-v1.json');raw=path.read_bytes();need(sha(raw)==CATALOG_SHA,'reviewed catalog changed')
    need(sha(Path(__file__).with_name('diagnosticpack.py').read_bytes())==TOOL_SHA,'reviewed selector changed')
    return json.loads(raw,object_pairs_hook=unique)
def core(members):
    out={};seen=set()
    for n,b in sorted(members.items()):
        k=key(n);need(k not in seen,'normalized member collision');seen.add(k)
        if k not in MUTABLE and k!=MEMBER:out[k]=sha(b)
    return out
def variant(stage):
    mode=stage['mode'];groups=stage['resolved_groups'];label='minimal' if mode=='minimal' else 'groups-'+sha(encoded(sorted(groups)))[:12]
    return label+'-'+CATALOG_SHA[:12]
def selected_bytes(tree,stage,version):
    need(stage.get('mode') in ('minimal','selected') and stage.get('catalog_scopes_validated') is True and stage.get('embed_manifest') is True,'unvalidated selected source stage')
    data={p.relative_to(tree).as_posix():p.read_bytes() for p in tree.rglob('*') if p.is_file()}
    need(MEMBER not in data and VERSION not in data,'source shadows package metadata')
    data[VERSION]=version
    value={'schema':'diagnostics-package-v1','variant':variant(stage),'selector_sha256':TOOL_SHA,'selection':stage,'immutable_members':core(data)}
    return encoded(value)
def _inspect(path,expected_sha=None):
    raw=Path(path).read_bytes();need(len(raw)<=64*1024*1024,'candidate archive cap')
    digest=sha(raw);need(expected_sha is None or digest==expected_sha,'actual candidate hash differs')
    unknown={'state':'legacy-unknown','archive_sha256':digest,'manifest_sha256':None,'available_groups':None,'required_zero_flags':{},'variant':None}
    if not zipfile.is_zipfile(io.BytesIO(raw)):return unknown  # no new generic legacy archive gate
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        names=z.namelist()
        # Preserve legacy/closed-profile treatment: absence is UNKNOWN, not a
        # new generic archive validation or capability waiver.
        if not any(n.replace('\\','/').lower()==MEMBER for n in names):return unknown
        need(len(names)<=4096,'archive member cap')
        canonical=[key(n) for n in names];need(len(canonical)==len(set(canonical)),'duplicate/case-alias archive member')
        name=names[canonical.index(MEMBER)];need(name==MEMBER and z.getinfo(name).file_size<=1024*1024,'noncanonical/large diagnostic manifest')
        manifest=z.read(name);m=json.loads(manifest,object_pairs_hook=unique)
        need(set(m)=={'schema','variant','selector_sha256','selection','immutable_members'} and m['schema']=='diagnostics-package-v1' and m['selector_sha256']==TOOL_SHA,'unknown selected manifest')
        c=catalog();s=m['selection'];need(isinstance(s,dict),'selection object absent');groups=set(c['groups']);keep=set(s.get('resolved_groups',[]))
        need(s.get('schema')=='diagnostic-selection-v1' and s.get('mode') in ('minimal','selected') and s.get('catalog_sha256')==CATALOG_SHA and keep<=groups,'selected catalog/mode/group identity')
        need(s.get('requested_groups')==s.get('resolved_groups')==s.get('available_groups')==sorted(keep) and s.get('omitted_groups')==sorted(groups-keep) and (s['mode']!='minimal' or not keep),'selected group resolution differs')
        zeros={f:'0' for g in groups-keep for f in c['groups'][g]['flags']}
        need(s.get('catalog_scopes_validated') is True and s.get('embed_manifest') is True and s.get('legacy_all_bypass') is False and s.get('required_zero_flags')==zeros and s.get('whole_console_forbidden')==MARKER,'selected validation/omitted contract differs')
        need(s.get('protected_policy')==c['protected_policy'] and s.get('replaceable_members')==sorted(MUTABLE) and s.get('unreviewed_policy')=='retain unchanged; no inferred removal','protected/unreviewed policy differs')
        for field in ('core_source_hashes','core_generated_hashes'):
            values=s.get(field);need(isinstance(values,dict) and values and not any(key(k) in MUTABLE for k in values),'mutable/absent source core identity')
            need(all(isinstance(v,str) and len(v)==64 and all(c in '0123456789abcdef' for c in v) for v in values.values()),'invalid source core digest')
        need(s.get('source_identity_sha256')==sha(json.dumps(s['core_source_hashes'],sort_keys=True,separators=(',',':')).encode()),'source core identity digest differs')
        scopes=s.get('scopes');need(isinstance(scopes,list) and len(scopes)==len(c['entries']),'incomplete reviewed scopes')
        for row,e in zip(scopes,c['entries']):
            need(all(row.get(k)==e[k] for k in ('id','group','path','function')) and row.get('source_sha256')==e['function_sha256'] and row.get('selected')==(e['group'] in keep),'reviewed scope/source identity differs')
            need(isinstance(row.get('generated_sha256'),str) and len(row['generated_sha256'])==64,'scope generated digest absent')
        need(m['variant']==variant(s),'selected variant identity differs')
        need(sum(x.file_size for x in z.infolist())<=256*1024*1024,'unpacked archive cap')
        actual=core({n:z.read(n) for n in names});need(m['immutable_members']==actual,'actual immutable package members differ')
    return {'state':'selected','archive_sha256':digest,'manifest_sha256':sha(manifest),'available_groups':sorted(keep),'required_zero_flags':zeros,'variant':m['variant']}
def inspect(path,expected_sha=None):
    try:return _inspect(path,expected_sha)
    except (OSError,ValueError,TypeError,KeyError,IndexError,AttributeError,zipfile.BadZipFile) as exc:
        raise ValueError('diagnostics: invalid actual archive: '+str(exc)) from exc
def zero(v):
    try:return math.isfinite(float(v)) and float(v)==0
    except (ValueError,TypeError):return str(v).lower()=='false'
def admit(info,configs,required=(),events=(),servers=1):
    flags={f:g for g,values in GROUP_FLAGS.items() for f in values}
    need(isinstance(required,(list,tuple)) and all(isinstance(g,str) for g in required) and len(required)==len(set(required)),'required groups must be distinct names')
    wanted=set(required);need(wanted<=set(flags.values()),'unknown required diagnostic group')
    normalized=[]
    for original in configs:
        cfg={}
        for k,v in original.items():
            if k.lower() in flags:
                need(k.lower() not in cfg,'case-alias diagnostic flag assignments')
                cfg[k.lower()]=v
        normalized.append(cfg)
        wanted.update(g for f,g in flags.items() if f in cfg and not zero(cfg[f]))
    wanted.update(EVENT_GROUPS[k] for k in events if k in EVENT_GROUPS)
    available=set(info['available_groups'] or [])
    need(not wanted or info['state']=='selected','requested diagnostic channels need a selected manifest; legacy capabilities UNKNOWN; rebuild --diagnostics GROUPS')
    need(wanted<=available,'requested diagnostic channel omitted: '+','.join(sorted(wanted-available))+'; rebuild --diagnostics GROUPS')
    zeros=info['required_zero_flags'];need(not zeros or servers==1,'omitted-diagnostic whole-console guard requires one server')
    for cfg in normalized:
        for f in zeros:need(f in cfg and zero(cfg[f]),'omitted '+f+' requires an explicit effective zero setting')
    return {'required_zero_flags':zeros,'whole_console_forbidden':MARKER if zeros else None,'requested_groups':sorted(wanted)}
def finish(info,actual,whole_console):
    reasons=[]
    for f in info.get('required_zero_flags',{}):
        if str(actual.get(f,''))!='0':reasons.append('diagnostics: actual omitted flag not0: '+f)
    if info.get('required_zero_flags'):
        if not isinstance(whole_console,str):reasons.append('diagnostics: no attributed whole console for omitted invariant marker')
        elif MARKER in whole_console:reasons.append('diagnostics: omitted diagnostic executed invariant marker')
    return reasons
def sidecar(archive):
    raw=Path(archive).read_bytes();info=inspect(archive);data={'schema':'diagnostics-build-sidecar-v1','archive_sha256':sha(raw),'capability':info,'authority':'selected embedded manifest only; legacy remains UNKNOWN'}
    dest=Path(archive).with_suffix('.diagnostics.json');fd,name=tempfile.mkstemp(prefix='.'+dest.name+'.',dir=dest.parent)
    try:
        with os.fdopen(fd,'wb') as f:f.write(encoded(data))
        os.replace(name,dest)
    finally:
        if os.path.exists(name):os.unlink(name)
    return dest


# KNOWN READERS (the release-report overlay ships). The default above is the overlay's
# catalog 82165fef5909, which declares about 25 more report groups than the catalog it replaced, so a minimal build
# strips 13,588 more bytes on every map. Every archive built before it keeps its exact reader, pinned by bytes, so
# no candidate already frozen or recorded changes how it reads:
#   82165fef5909: diagnostic_readers/82165fef5909_v1 (overlay manifest format v1);
#   1d1095862ac9: diagnostic_readers/1d1095862ac9_v1 (the default until this change, byte for byte).
# An archive routes by its own manifest's catalog_sha256; anything else goes to the default, unchanged.
_default_inspect = inspect
_default_admit = admit
_default_finish = finish
_KNOWN_READERS = {
    '82165fef5909b7f3b66d00d485c2a501ada35dff7801f61ee94aa8e684567072': ('82165fef5909_v1', {
        'diagnostic_manifest.py': '3079e4fef0b98ed1e55ffff305e543ff2de16c059d4743466a2e5026683e036c',
        'diagnostics-v1.json': '82165fef5909b7f3b66d00d485c2a501ada35dff7801f61ee94aa8e684567072',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    '1d1095862ac90e402aa97102b45bf1b3310a0bdf8695a4f9da72d9fdaefdd3f3': ('1d1095862ac9_v1', {
        'diagnostic_manifest.py': 'bb9090a161a51d0be278c3480191b5ba83f6ea4285b2d42be58da09c292eac3d',
        'diagnostics-v1.json': '1d1095862ac90e402aa97102b45bf1b3310a0bdf8695a4f9da72d9fdaefdd3f3',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    '61154cd18f9b1f90f29f7bbdc55259fedcc411da2ea067e30ce6ae387527e367': ('61154cd18f9b_v1', {
        'diagnostic_manifest.py': '71d17e0a6fca549f9c852f67231dd2affc38e21a893ac1539717f3f1c107f5f8',
        'diagnostics-v1.json': '61154cd18f9b1f90f29f7bbdc55259fedcc411da2ea067e30ce6ae387527e367',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    '4b3fe109dbc33b5b5420c699b6917af499173dc0f35f6193326203be9558241b': ('4b3fe109dbc3_v1', {
        'diagnostic_manifest.py': '21b4b4e004a24cfb5ff42dc72eb9ed297039f705f9bb129a8313b58b9a9b0926',
        'diagnostics-v1.json': '4b3fe109dbc33b5b5420c699b6917af499173dc0f35f6193326203be9558241b',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    'f0f55065606c8c5374655557de5818cf32945d5927a4a932b146a72b1c7ecb8a': ('f0f55065606c_v1', {
        'diagnostic_manifest.py': '473616fd697c6f8cae400520b4f62345092ff74fe036b518b41bdcaefa193096',
        'diagnostics-v1.json': 'f0f55065606c8c5374655557de5818cf32945d5927a4a932b146a72b1c7ecb8a',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    '29664f5a2ac63598a8773ece5cfc8475b401cfcfd9bc0aa5c9290926644b8f2f': ('29664f5a2ac6_v1', {
        'diagnostic_manifest.py': '5de9bba0ce76ce004131596eba748d20c508ede40c454eadb433a34deecefcac',
        'diagnostics-v1.json': '29664f5a2ac63598a8773ece5cfc8475b401cfcfd9bc0aa5c9290926644b8f2f',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    '58a893c018eb51d010bb99e88c0344c6f6af7124dba31f2fbaa5be2aed61935e': ('58a893c018eb_v1', {
        'diagnostic_manifest.py': 'ecf1e87d25f95192e075902caf23f7c84eef28b96b3d923d397c93e83ff96879',
        'diagnostics-v1.json': '58a893c018eb51d010bb99e88c0344c6f6af7124dba31f2fbaa5be2aed61935e',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    '9d44583c25332e504f1f1fa2db05394d4916c9223d335f28dac9e97a1cdeebb4': ('9d44583c2533_v1', {
        'diagnostic_manifest.py': '99c881dfc6cd49c3ef31504cecac306f044b1ffce63f9900d3ecf68b5ac6c568',
        'diagnostics-v1.json': '9d44583c25332e504f1f1fa2db05394d4916c9223d335f28dac9e97a1cdeebb4',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    'f54e41aa59f62c479dbb3a06619dfee71d2e28e3edcd8257bc2b2dd67039d516': ('f54e41aa59f6_v1', {
        'diagnostic_manifest.py': '2b9224bb11916c246701bd882edd467c6f322bed6163798f5a2656538e410cd2',
        'diagnostics-v1.json': 'f54e41aa59f62c479dbb3a06619dfee71d2e28e3edcd8257bc2b2dd67039d516',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    'cebc89345adeee3c37adfd42d6923a16d7f6a8fee51f32f14a8c5b5b1be37f2b': ('cebc89345ade_v1', {
        'diagnostic_manifest.py': 'd3ba4f6f9f46918e638b8c5115dd79fda8a2f35d81961d460e4d8767e20d0d01',
        'diagnostics-v1.json': 'cebc89345adeee3c37adfd42d6923a16d7f6a8fee51f32f14a8c5b5b1be37f2b',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    '93cd0e507fe6381e587d73ac184a2924253e47cf61af03bd8e46bc0dcd5daf3c': ('93cd0e507fe6_v1', {
        'diagnostic_manifest.py': '6be97c02a452d03230bf1f44e128814abf7f36cdbf23a5c1b35d07a31ba0fd85',
        'diagnostics-v1.json': '93cd0e507fe6381e587d73ac184a2924253e47cf61af03bd8e46bc0dcd5daf3c',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    '65f72e351c753303fa5e571b9d0b29d9420d2d4fae686913ffa487e6fa6ff12d': ('65f72e351c75_v1', {
        'diagnostic_manifest.py': 'b5c023a327f50112a52835389c164c935ba9a55cf02b35013e82e245de67e8f4',
        'diagnostics-v1.json': '65f72e351c753303fa5e571b9d0b29d9420d2d4fae686913ffa487e6fa6ff12d',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    '41a6a7d175cc3d25134942b6a09fb423fe0cb3326fcac4afe04b4a48c025b6c7': ('41a6a7d175cc_v1', {
        'diagnostic_manifest.py': '2a240f6c362be826cce17a955b61edcd0106939ef787a570de1b97b46480f56d',
        'diagnostics-v1.json': '41a6a7d175cc3d25134942b6a09fb423fe0cb3326fcac4afe04b4a48c025b6c7',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    'ebd58a03f283480bda9c807079ab7d04ea4ecb3bf9ffbd502376cccf44906679': ('ebd58a03f283_v1', {
        'diagnostic_manifest.py': 'c90d632464d92724eb6c7a33c690613008e6fe3bd63421f6faa181a0f868914d',
        'diagnostics-v1.json': 'ebd58a03f283480bda9c807079ab7d04ea4ecb3bf9ffbd502376cccf44906679',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    'f11127e364e6b5e42e5fe1298d9ecd9bef6fa5384717b25ad94c7fea86847a1b': ('f11127e364e6_v1', {
        'diagnostic_manifest.py': '56f024b3a0ffb01288d8984cb40fd085e7879fd178f3152fc4180825e21dc7d2',
        'diagnostics-v1.json': 'f11127e364e6b5e42e5fe1298d9ecd9bef6fa5384717b25ad94c7fea86847a1b',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
    '3c8899abbcc8ea7e7e21d1fa85ed300e422067b647d918b00f1aee806391f152': ('3c8899abbcc8_v1', {
        'diagnostic_manifest.py': '34f3b45cc969eeacae00a41da6100cb84284fec7a0b45320c3da5342bbaa5c1b',
        'diagnostics-v1.json': '3c8899abbcc8ea7e7e21d1fa85ed300e422067b647d918b00f1aee806391f152',
        'diagnosticpack.py': '589f22f6fda2230c8cffe24a51ec5f53a3e1f197d4a5d5bd437c67906191a779'}),
}
_KNOWN_CACHE = {}
# kept for any caller that named the 82165fef5909 reader by its old constants
_INSPECTION_821_CATALOG = '82165fef5909b7f3b66d00d485c2a501ada35dff7801f61ee94aa8e684567072'
_INSPECTION_821_READER = _KNOWN_READERS[_INSPECTION_821_CATALOG][1]['diagnostic_manifest.py']


def _known_reader(catalog_sha):
    """Load one fixed, immutable known version by its catalog; never change sys.path."""
    import types
    folder, files = _KNOWN_READERS[catalog_sha]
    root = Path(__file__).resolve().parent / 'diagnostic_readers' / folder
    try:
        need(root.is_dir() and not root.is_symlink() and not root.parent.is_symlink(),
             'known inspection resource directory missing/symlink')
        verified = {}
        for name, expected in files.items():
            path = root / name
            need(path.is_file() and not path.is_symlink(), 'known inspection resource missing/symlink: '+name)
            raw = path.read_bytes()
            need(sha(raw) == expected, 'known inspection resource changed: '+name)
            verified[name] = raw
        if catalog_sha not in _KNOWN_CACHE:
            module = types.ModuleType(__name__+'._inspection_'+folder)
            module.__file__ = str(root / 'diagnostic_manifest.py')
            # Execute the bytes already checked above, not a second unverified
            # import read. Its own catalog() repeats catalog/selector checks.
            exec(compile(verified['diagnostic_manifest.py'], module.__file__, 'exec'), module.__dict__)
            need(module.CATALOG_SHA == catalog_sha and module.TOOL_SHA == files['diagnosticpack.py'],
                 'known inspection resource identities differ')
            _KNOWN_CACHE[catalog_sha] = module
        return _KNOWN_CACHE[catalog_sha]
    except OSError as exc:
        raise ValueError('diagnostics: known inspection resources unavailable: '+str(exc)) from exc


def _inspection_821_reader():
    return _known_reader(_INSPECTION_821_CATALOG)


def _inspection_catalog_hint(path):
    """Routing hint only; the chosen exact reader still validates the archive."""
    try:
        raw = Path(path).read_bytes()
        if len(raw) > 64*1024*1024 or not zipfile.is_zipfile(io.BytesIO(raw)):
            return None
        with zipfile.ZipFile(io.BytesIO(raw)) as archive:
            names = archive.namelist()
            if len(names) > 4096 or MEMBER not in names or archive.getinfo(MEMBER).file_size > 1024*1024:
                return None
            value = json.loads(archive.read(MEMBER), object_pairs_hook=unique)
            selection = value.get('selection')
            if isinstance(selection, dict):
                return selection.get('catalog_sha256')
    except (OSError, ValueError, TypeError, KeyError, AttributeError, zipfile.BadZipFile, RuntimeError, NotImplementedError):
        pass
    # Invalid, legacy and unknown identities go to the unchanged default
    # validator, which preserves its original refusal/UNKNOWN behavior.
    return None


def inspect(path, expected_sha=None):
    hint = _inspection_catalog_hint(path)
    if hint in _KNOWN_READERS:
        result = _known_reader(hint).inspect(path, expected_sha)
        need(result['state'] == 'selected', 'known inspection identity absent')
        result['inspection_catalog_sha256'] = hint
        result['inspection_reader_sha256'] = _KNOWN_READERS[hint][1]['diagnostic_manifest.py']
        return result
    return _default_inspect(path, expected_sha)


def _inspection_reader_for_info(info):
    identity = info.get('inspection_catalog_sha256')
    reader = info.get('inspection_reader_sha256')
    if identity is None and reader is None:
        need(not any(str(info.get('variant', '')).endswith('-'+c[:12]) for c in _KNOWN_READERS),
             'known inspection info missing reader identity; inspect actual archive again')
        return None
    need(identity in _KNOWN_READERS and reader == _KNOWN_READERS[identity][1]['diagnostic_manifest.py']
         and info.get('state') == 'selected', 'unknown inspection info identity')
    known = _known_reader(identity)
    available = info.get('available_groups')
    need(isinstance(available, list) and all(isinstance(group, str) for group in available)
         and available == sorted(set(available)) and set(available) <= set(known.GROUP_FLAGS),
         'known inspection group summary differs')
    expected_zeros = {flag: '0' for group, flags in known.GROUP_FLAGS.items()
                      if group not in available for flag in flags}
    need(info.get('required_zero_flags') == expected_zeros
         and str(info.get('variant', '')).endswith('-'+identity[:12]),
         'known inspection omitted/variant summary differs')
    need(all(isinstance(info.get(key), str) and len(info[key]) == 64
             and all(char in '0123456789abcdef' for char in info[key])
             for key in ('archive_sha256', 'manifest_sha256')),
         'known inspection actual archive/manifest identity absent')
    return known


def admit(info, configs, required=(), events=(), servers=1):
    reader = _inspection_reader_for_info(info)
    if reader is not None:
        return reader.admit(info, configs, required, events, servers)
    return _default_admit(info, configs, required, events, servers)


def finish(info, actual, whole_console):
    reader = _inspection_reader_for_info(info)
    if reader is not None:
        return reader.finish(info, actual, whole_console)
    return _default_finish(info, actual, whole_console)


def validate_required_groups(required):
    """Queue schema check only; it supplies no actual archive capability. The default's groups are the overlay's,
    a superset of every known reader's, so the default answers."""
    original_info = {'state': 'selected', 'available_groups': list(GROUP_FLAGS), 'required_zero_flags': {}}
    return _default_admit(original_info, [], required=required)
