#!/usr/bin/env python3
"""Thin official MCP SDK 1.26 bridge; all application rules live in ssak_core.
No filesystem access to media. Local registration is constrained by the daemon.
"""
import argparse
import contextlib
import json
import os
from pathlib import Path
import httpx
import anyio
import mcp.types as types
from mcp.server.lowlevel import Server
from mcp.server.stdio import stdio_server
from mcp.server.streamable_http_manager import StreamableHTTPSessionManager
from starlette.applications import Starlette
from starlette.routing import Mount
import uvicorn
import contextvars

base = os.environ.get('SSAK_URL', 'http://127.0.0.1:8788')
def local_token():
    token = os.environ.get('SSAK_TOKEN')
    if token:
        return token
    data = Path(os.environ.get('SSAK_DATA', str(Path.home()/'.local/share/ssak')))
    return (data/'token').read_text()
auth = contextvars.ContextVar('auth', default=None)
server = Server('ssak', version='0.1.0-dev')
S = {'type': 'string', 'minLength': 1, 'maxLength': 256}
I = {'type': 'integer', 'minimum': 0}
B = {'type': 'boolean'}
pagination = {'offset': I, 'limit': {'type': 'integer', 'minimum': 1, 'maximum': 100}}
job_options = {'media_id': S, 'language': S, 'diarization': B, 'identification': B, 'expected_speakers': {'type': 'integer', 'minimum': 0, 'maximum': 12}, 'diarization_engine': {'enum':['sherpa','nemotron']}, 'audio_track': I, 'idempotency_key': S, 'reference_ids': {'type': 'array', 'items': S, 'maxItems': 12}}
# name: method, path, properties, required
catalog = {
 'ssak_capabilities': ('GET', '/v1/capabilities', {}, []),
 'ssak_register_media': ('POST', '/v1/media/import', {'filename': S}, ['filename']),
 'ssak_submit_transcription': ('POST', '/v1/jobs', job_options, ['media_id']),
 'ssak_list_jobs': ('GET', '/v1/jobs', pagination, []),
 'ssak_get_job': ('GET', '/v1/jobs/{id}', {'id': S}, ['id']),
 'ssak_cancel_job': ('POST', '/v1/jobs/{id}/cancel', {'id': S}, ['id']),
 'ssak_list_transcripts': ('GET', '/v1/transcripts', pagination, []),
 'ssak_get_transcript': ('GET', '/v1/transcripts/{id}', {'id': S, 'version': {'type': 'integer', 'minimum': -1}}, ['id']),
 'ssak_get_segments': ('GET', '/v1/transcripts/{id}/segments', {'id': S, **pagination, 'version': {'type': 'integer', 'minimum': -1}}, ['id']),
 'ssak_review_transcript': ('POST', '/v1/transcripts/{id}/reviews', {'id': S, 'base_version': I, 'changes': {'type': 'array', 'minItems': 1, 'maxItems': 4000, 'items': {'type': 'object'}}, 'reason': {'type': 'string', 'maxLength': 4096}}, ['id', 'base_version', 'changes']),
 'ssak_reanalyze': ('POST', '/v1/transcripts/{id}/reanalyze', {'id': S, 'expected_speakers': I}, ['id']),
 'ssak_identify': ('POST', '/v1/transcripts/{id}/identify', {'id': S, 'reference_ids': {'type': 'array', 'items': S, 'minItems': 1, 'maxItems': 12}}, ['id', 'reference_ids']),
 'ssak_register_reference': ('POST', '/v1/references', {'media_id': S, 'start_ms': I, 'end_ms': I, 'label': S, 'consent': B, 'purpose': S}, ['media_id', 'start_ms', 'end_ms', 'label', 'consent', 'purpose']),
 'ssak_list_references': ('GET', '/v1/references', pagination, []),
 'ssak_export_transcript': ('GET', '/v1/transcripts/{id}/export', {'id': S, 'format': {'enum': ['json', 'txt', 'srt', 'vtt', 'handoff']}, 'version': {'type': 'integer', 'minimum': -1}, 'part_offset': I}, ['id']),
 'ssak_verify_transcript': ('GET', '/v1/transcripts/{id}/verify', {'id': S}, ['id'])
}

@server.list_tools()
async def list_tools():
    return [types.Tool(name=name, description=f'SSA-K {name.removeprefix("ssak_")}. Authenticated daemon operation. Media registration uses configured import directory only. IDs refer to existing resources.', inputSchema={'type': 'object', 'properties': spec[2], 'required': spec[3], 'additionalProperties': False}) for name, spec in catalog.items()]

@server.call_tool()
async def call_tool(name, arguments):
    if name not in catalog:
        raise ValueError('Unknown tool')
    method, path, _, _ = catalog[name]
    args = dict(arguments)
    if '{id}' in path:
        from urllib.parse import quote
        path = path.replace('{id}', quote(args.pop('id'), safe=''))
    offset = args.pop('part_offset', 0)
    credential = auth.get()
    if credential is None:
        credential = 'Bearer ' + local_token()
    async with httpx.AsyncClient(base_url=base, headers={'Authorization': credential}, trust_env=False, timeout=60) as client:
        response = await client.request(method, path, params=args if method == 'GET' else None, json=args if method != 'GET' else None)
    result = response.json()
    if name == 'ssak_export_transcript' and response.is_success:
        content = result.pop('content')
        result['content_part'] = content[offset:offset+32768]
        result['part_offset'] = offset
        result['next_offset'] = offset+32768 if offset+32768 < len(content) else None
        result['total_characters'] = len(content)
    encoded = json.dumps(result, ensure_ascii=False)
    if len(encoded) > 131072 and name == 'ssak_get_transcript':
        # Explicit reference; segment pagination preserves complete retrieval.
        result = {'transcript_id': result['transcript_id'], 'integrity': result['integrity'], 'large_result': True, 'segments_tool': 'ssak_get_segments', 'export_tool': 'ssak_export_transcript'}
        encoded = json.dumps(result)
    return types.CallToolResult(content=[types.TextContent(type='text', text=encoded)], isError=not response.is_success)

async def stdio():
    async with stdio_server() as (reader, writer):
        await server.run(reader, writer, server.create_initialization_options())

manager = StreamableHTTPSessionManager(app=server, json_response=True, stateless=True)
async def endpoint(scope, receive, send):
    headers = {k.decode().lower(): v.decode() for k, v in scope.get('headers', [])}
    if 'origin' in headers or headers.get('host', '') not in (os.environ.get('SSAK_MCP_ALLOWED_HOST','127.0.0.1:8788'), '127.0.0.1:8788', 'localhost:8788', '127.0.0.1:'+os.environ.get('SSAK_MCP_PORT','8789'), 'localhost:'+os.environ.get('SSAK_MCP_PORT','8789')):
        await send({'type': 'http.response.start', 'status': 403, 'headers': []})
        await send({'type': 'http.response.body', 'body': b'Origin/Host denied'})
        return
    credential = headers.get('authorization', '')
    async with httpx.AsyncClient(trust_env=False) as client:
        checked = await client.get(base+'/v1/health', headers={'Authorization': credential})
    if checked.status_code != 200:
        await send({'type': 'http.response.start', 'status': 401, 'headers': []})
        await send({'type': 'http.response.body', 'body': b'Unauthorized'})
        return
    reset = auth.set(credential)
    try:
        await manager.handle_request(scope, receive, send)
    finally:
        auth.reset(reset)

@contextlib.asynccontextmanager
async def lifespan(app):
    async with manager.run():
        yield
app = Starlette(routes=[Mount('/mcp', app=endpoint)], lifespan=lifespan)
# Mount redirects /mcp to /mcp/; exact path wrapper avoids transport redirects.
async def http_app(scope, receive, send):
    if scope['type'] == 'http' and scope['path'] in ('/mcp', '/mcp/'):
        await endpoint(scope, receive, send)
    else:
        await app(scope, receive, send)

if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--stdio', action='store_true')
    parser.add_argument('--http', action='store_true')
    args = parser.parse_args()
    if args.http:
        uvicorn.run(http_app, host='127.0.0.1', port=int(os.environ.get('SSAK_MCP_PORT', '8789')), log_level='warning')
    else:
        anyio.run(stdio)
