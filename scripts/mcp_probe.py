#!/usr/bin/env python3
import asyncio
import time
import json
import os
import httpx
import sys
from pathlib import Path
from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client
from mcp.client.streamable_http import streamable_http_client

async def check(session, tid):
    init = await session.initialize()
    tools = await session.list_tools()
    assert len(tools.tools) >= 16
    result = await session.call_tool('ssak_get_transcript', {'id': tid})
    assert not result.isError, result
    transcript = json.loads(result.content[0].text)
    verify = await session.call_tool('ssak_verify_transcript', {'id': tid})
    assert json.loads(verify.content[0].text)['status'] == 'intact'
    media = await session.call_tool('ssak_register_media', {'filename': 'jfk.wav'})
    assert not media.isError, media
    mid = json.loads(media.content[0].text)['media_id']
    submitted = await session.call_tool('ssak_submit_transcription', {'media_id': mid, 'language': 'en'})
    assert not submitted.isError, submitted
    j = json.loads(submitted.content[0].text)
    start = time.monotonic()
    while j['state'] in ('queued','running'):
        assert time.monotonic()-start < 180
        await asyncio.sleep(.15)
        queried = await session.call_tool('ssak_get_job', {'id': j['job_id']})
        j = json.loads(queried.content[0].text)
    assert j['state'] == 'completed', j
    recovered = await session.call_tool('ssak_get_transcript', {'id': j['transcript_id']})
    assert not recovered.isError and json.loads(recovered.content[0].text)['segments']
    negative = await session.call_tool('ssak_get_transcript', {'id': 'unknown'})
    assert negative.isError and json.loads(negative.content[0].text)['code'] == 'NOT_FOUND'
    return {'submitted_job_id': j['job_id'], 'submitted_transcript_id': j['transcript_id'], 'protocol': init.protocolVersion, 'tools': len(tools.tools), 'transcript_id': transcript['transcript_id'], 'digest': transcript['integrity']['content_sha256']}

async def main():
    tid = sys.argv[1]
    root = Path(__file__).resolve().parents[1]
    params = StdioServerParameters(command=sys.executable, args=[str(root/'interfaces/mcp/bridge.py'), '--stdio'], env=dict(os.environ))
    async with stdio_client(params) as (r,w):
        async with ClientSession(r,w) as session:
            stdio = await check(session, tid)
    token = os.environ.get('SSAK_TOKEN') or (Path(os.environ['SSAK_DATA'])/'token').read_text()
    async with httpx.AsyncClient(headers={'Authorization':'Bearer '+token}, trust_env=False) as http_client, streamable_http_client(os.environ.get('SSAK_URL','http://127.0.0.1:8788')+'/mcp', http_client=http_client) as (r,w,_):
        async with ClientSession(r,w) as session:
            http = await check(session, tid)
    assert stdio['digest'] == http['digest']
    print(json.dumps({'stdio':stdio, 'http':http}, indent=2))
if __name__ == '__main__':
    asyncio.run(main())
