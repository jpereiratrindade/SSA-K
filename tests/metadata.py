#!/usr/bin/env python3
"""Contract regression against a real transcribed record in an isolated daemon.
SSAK_URL / SSAK_TOKEN / SSAK_OTHER_TOKEN / SSAK_TRANSCRIPT supplied by harness.
No inference mocks; this test does not provision or touch private storage.
"""
import concurrent.futures,json,os,urllib.request,urllib.error
base=os.environ['SSAK_URL'];tid=os.environ['SSAK_TRANSCRIPT'];path='/v1/transcripts/'+tid

def call(suffix='',data=None,token=None,expect=200,method=None):
 req=urllib.request.Request(base+path+suffix,data=json.dumps(data).encode() if data is not None else None,headers={'Authorization':'Bearer '+(token or os.environ['SSAK_TOKEN']),'Content-Type':'application/json'},method=method)
 try:
  with urllib.request.urlopen(req,timeout=30) as r:status,value=r.status,json.load(r)
 except urllib.error.HTTPError as e:status,value=e.code,json.load(e)
 assert status==expect,(status,value)
 return value
original=call();exports={fmt:call('/export?format='+fmt)['content_sha256'] for fmt in ['json','txt','srt','vtt','handoff']}
assert call('/metadata')['version']==0
fields={'title':'Ensaio de campo','project':'Projeto público de teste','participants':'Informação declarada','location':'Campo','tags':['áudio','teste'],'notes':'Notas de contexto; sem identificação vocal automática.'}
payload={'base_version':0,'fields':fields}
for data in [{**payload,'extra':True},{'base_version':-1,'fields':fields},{'base_version':0,'fields':{**fields,'title':'á'*257}},{'base_version':0,'fields':{**fields,'tags':['x','x']}},{'base_version':0,'fields':{**fields,'notes':None}},{'base_version':0,'fields':{**fields,'tags':['x']*21}}]:
 call('/metadata',data,expect=400)
if os.environ.get('SSAK_OTHER_TOKEN'):
 call('/metadata',token=os.environ['SSAK_OTHER_TOKEN'],expect=404)
 call('/metadata',payload,token=os.environ['SSAK_OTHER_TOKEN'],expect=404)
def save(_):
 try:return call('/metadata',payload)['version']
 except AssertionError as e:
  assert e.args[0][0]==409,e
  return 'conflict'
with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:versions=list(pool.map(save,range(2)))
assert set(versions)=={1,'conflict'},versions
saved=call('/metadata');assert saved['fields']==fields and saved['version']==1
assert call()==original
for fmt,digest in exports.items():assert call('/export?format='+fmt)['content_sha256']==digest
assert call('/verify')['status']=='intact'
# A record with metadata remains deletable; dependency cleanup belongs to core.
if os.environ.get('SSAK_METADATA_DELETE')=='1':
 call(method='DELETE');call('/metadata',expect=404)
print(json.dumps({'status':'pass','checks':['ACL read/write' if os.environ.get('SSAK_OTHER_TOKEN') else 'ACL not exercised by this caller','UTF-8 limits / validation','simultaneous saves: 200 + 409','original and all five exports unchanged','verify intact','delete dependency cleanup' if os.environ.get('SSAK_METADATA_DELETE')=='1' else 'persistence checked by consumer harness']}))
