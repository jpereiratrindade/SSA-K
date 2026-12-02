# SSA-K — Sister-Studio-Audio-Kernel

Kernel C++26 independente para áudio/vídeo, ASR local e acervo persistente.
Pré-release funcional; liberação estável depende dos gates em
[docs/acceptance-report.md](docs/acceptance-report.md). Simples e leve. Sempre
pronto. Sempre incompleto — funcional hoje, com limitações explícitas.

Implementados: CLI, REST autenticada e MCP stdio/Streamable HTTP pelo SDK oficial,
fila SQLite, áudio/vídeo e faixa selecionável, Whisper CPU local, diarização
sherpa/Nemotron extraída, referências autorizadas e matching com abstenção,
revisão não destrutiva, reanálise sem repetir ASR, TXT/JSON/SRT/VTT, lote,
idempotência, cancelamento, integridade, backup e restauração. Nenhum serviço
do Sister-Studio é necessário em runtime. [Mapa de extração](docs/extraction-map.md).

## Compilar

Perfil validado: Linux Fedora 44, GCC/libstdc++ 16.2.1, CMake 4.3, Ninja,
SQLite 3.51.2, OpenSSL 3.5.9, nlohmann/json **3.12.0 exato**, FFmpeg/FFprobe.
Não há downgrade de C++26. Dependências nativas devem estar instaladas.

```bash
cmake --preset release
cmake --build --preset release --parallel 2
ctest --preset release --output-on-failure
python3 -m venv .venv
.venv/bin/pip install -r adapters/requirements.txt -r interfaces/mcp/requirements.txt
cmake --install build/release --prefix "$HOME/.local"
```

Para diarização nativa, fornecer explicitamente o runtime instalado, sem depender
de caminhos do Studio:

```bash
cmake --preset release -DSSAK_SHERPA_ROOT=/absolute/sherpa-runtime \
  -DSSAK_NEMO_ROOT=/absolute/nemo-runtime
cmake --build --preset release --parallel 2
```

Pesos não são baixados pelo daemon. Reutilizar snapshot local de Whisper
CTranslate2 (model.bin, config.json, tokenizer.json e vocabulário), ou diretório
local Transformers. Perfil CPU int8 é validado com Faster-Whisper small; o perfil
Transformers Whisper base também foi medido em CPU e AMD ROCm 7.2.1 na RX 7900 XTX.
Resultados e limites em [consolidação operacional](docs/consolidation-v0.1.0-dev.md). Para sherpa, diretório
com sherpa-onnx-pyannote-segmentation-3-0/model.onnx e identity-campplus.onnx.
Nemotron usa model.gguf e helper nativo próprio. Licenças em THIRD_PARTY_NOTICES.md.

## Executar

Copiar deployments/config.example.json para configuração privada e substituir os
caminhos absolutos. Usar o Python do venv. JSON foi escolhido como configuração
para aproveitar o parser já existente. Nunca incluir credenciais no Git.

```bash
ssakd --config /absolute/config.json
# Outro terminal: mesmo data_dir configurado no daemon
export SSAK_DATA=/absolute/private/ssak-data
export SSAK_PYTHON=/absolute/venv/bin/python
ssak doctor
ssak transcribe ./recording.wav --language pt --diarize --wait
ssak jobs list
ssak transcripts list
ssak transcripts verify "$TRANSCRIPT_ID"
ssak transcripts export "$TRANSCRIPT_ID" --format srt
ssak batch transcribe ./collection --language pt --wait --manifest ./manifest.json
ssak backup before-maintenance
```

`--output human` pede apresentação legível; o padrão é JSON.

Código 0 indica sucesso, 1 erro, 2 falha parcial de lote. --wait não cancela job
quando expira. Originais permanecem disponíveis na versão 0; revisões usam
base_version e retornam 409 se houver concorrência. Exemplo de revisão:
`{"base_version":0,"changes":[{"segment_id":"seg-000001","text":"Correção."}]}`.
Aplicar com `ssak transcripts review ID --file review.json`; recuperar a versão
mais recente com `ssak transcripts get ID --version -1`.

REST, exemplos mínimos:

```bash
export SSAK_TOKEN="$(cat "$SSAK_DATA/token")"
curl -fsS -H "Authorization: Bearer $SSAK_TOKEN" http://127.0.0.1:8788/v1/health
curl -fsS -H "Authorization: Bearer $SSAK_TOKEN" \
  -F file=@recording.wav http://127.0.0.1:8788/v1/media
curl -fsS -H "Authorization: Bearer $SSAK_TOKEN" -H 'Content-Type: application/json' \
  -H 'Idempotency-Key: example-001' -d '{"media_id":"MEDIA_ID","language":"pt"}' \
  http://127.0.0.1:8788/v1/jobs
```

[OpenAPI](contracts/openapi.json) e [schema de transcrição](contracts/transcript-1.schema.json).
REST exporta envelope com content, digest e versão; a CLI imprime os bytes do
conteúdo. Listagens resumidas não incluem o texto da transcrição.

MCP local stdio: executar `ssak mcp --stdio` com SSAK_PYTHON apontando para o
venv. Antes de instalar, definir SSAK_MCP_BRIDGE para o caminho absoluto de
interfaces/mcp/bridge.py. O cliente precisa herdar SSAK_DATA ou SSAK_TOKEN.
Configuração de cliente em deployments/mcp-client.example.json.

MCP HTTP: iniciar a ponte com `SSAK_MCP_PORT=28789 ssak mcp --http` e configurar
mcp_port=28789 no daemon; clientes usam `http://127.0.0.1:8788/mcp` com Bearer.
A porta 28789 evita um serviço preexistente na máquina de desenvolvimento.
Somente loopback está habilitado. OAuth/TLS remoto não é perfil validado.
Registro de mídia por MCP aceita apenas um nome simples dentro do import_dir;
clientes sem acesso a esse diretório fazem upload REST e usam media_id.
Exportações grandes são retornadas em partes com next_offset; segmentos são
paginados. Não há exclusão via tools MCP.

## Verificar e operar

```bash
cmake --preset sanitizers
cmake --build --preset sanitizers --parallel 2
ctest --preset sanitizers --output-on-failure
# Preparação explícita de fixtures públicas, com download:
python3 scripts/prepare_fixtures.py
# Daemon configurado e ponte HTTP em execução:
.venv/bin/python tests/integration.py
.venv/bin/python tests/recovery.py
.venv/bin/python scripts/mcp_probe.py "$TRANSCRIPT_ID"
.venv/bin/python scripts/metrics.py
```

Os testes de integração usam credenciais test-alice-token/alice e
test-bob-token/bob configuradas apenas no ambiente de teste. Não usar esses
valores em configuração de produção. Relatórios reproduzíveis em docs/evidence.

[Operação e restauração](docs/operations.md), [integridade](docs/integrity.md),
[segurança](SECURITY.md), [consumidor RRS-W](examples/rrsw_consumer.py).
Units systemd de usuário em deployments/; instalação/ativação é escolha explícita
do operador, não ocorre ao compilar. O CI executa unitários/sanitizers, inferência
CPU real e MCP; gera artefato instalável. O gate estável recusa qualquer critério
sem pass. Commits e CI são publicados no GitHub; a versão permanece `0.1.0-dev`,
sem tag estável enquanto a identificação humana autorizada estiver pendente.


Consolidação: `device` (`cpu` ou `cuda:N`, também para ROCm), `threads`, `model`
e `precision` (`auto`, `int8`, `float32`, `float16`, `bfloat16`) são configuráveis.
`auto` preserva CPU int8 para CTranslate2 e escolhe float32/float16 para
Transformers em CPU/GPU. O Python configurado deve conter o backend adequado.
Não há fallback silencioso. Pesos CTranslate2 permanecem no perfil CPU;
ROCm usa pesos Transformers. Residência foi avaliada no benchmark explícito;
a operação normal continua sem modelos residentes entre jobs.

Para concluir uma instalação em prefixo independente, gerar configuração e units
com o mesmo venv (instala dependências Python explicitamente; não baixa pesos):

```bash
ssak-install-runtime --prefix /absolute/prefix \
  --config-dir /absolute/config --unit-dir /absolute/units \
  --data-dir /absolute/private/data --model /absolute/local/model \
  --import-dir /absolute/authorized/imports
```

O instalador recusa sobrescrever configurações e não chama `systemctl`.
`--venv /absolute/existing/venv` permite reutilizar um ambiente escolhido.
A ativação das units fica a cargo do operador. Exportação `--format handoff`
produz a projeção mínima versionada para RRS-W, com âncoras temporais, sem mídia
ou referências biométricas. O consumidor demonstra registro e recuperação da fonte.
