# Aceitação SSA-K 0.1.0-dev

Data: 2026-12-02. Implementação testada: `d9d0d7c`. **Pré-release funcional; gate estável bloqueado por A04.**

Os resultados abaixo vêm de mídia e processos reais. Testes sintéticos de identificação são apresentados separadamente e não validam identidade humana. Nenhuma alteração foi feita no checkout do Sister-Studio, que permanece no baseline `59c1cf6`. A autonomia foi demonstrada em contêiner sem rede e sem Studio, preservando o serviço em uso no host.

| Critério | Estado | Evidência e limite |
|---|---|---|
| A01 | **pass** | Clone independente e contêiner Fedora 44: GCC 16.2.1, CMake 4.3, C++26 sem downgrade. [clean-test.log](evidence/clean-test.log), [container-verification.log](evidence/container-verification.log) |
| A02 | **pass** | Fala portuguesa real CML-TTS, Whisper small CPU local; quatro exportações e JSON Schema validados. [integration.json](evidence/integration.json), [schema-validation.json](evidence/schema-validation.json), [fixtures.json](evidence/fixtures.json) |
| A03 | **pass** | Vídeo de câmera e fala humana reais JFK Library, domínio público; áudio atrasado 2000 ms preservado. Seleção da segunda faixa em fixture de duas faixas e vídeo sem áudio testados. [recorded-video.json](evidence/recorded-video.json), [recorded-video-source.json](evidence/recorded-video-source.json), [integration.json](evidence/integration.json), [edge-cases.json](evidence/edge-cases.json) |
| A04 | **blocked** | Diarização real sherpa/Nemotron passou. Identificação e revisão completas com referências sintéticas passaram. Validação com referências humanas especificamente consentidas aguarda indicação do usuário; licença pública não foi tratada como consentimento biométrico. [nemotron.json](evidence/nemotron.json), [identity-synthetic.json](evidence/identity-synthetic.json), [integration.json](evidence/integration.json) |
| A05 | **pass** | CLI, REST/httpx e cliente oficial MCP independente submetem e recuperam resultados reais. Stdio e Streamable HTTP negociaram 2025-11-25. [mcp-probe.json](evidence/mcp-probe.json), [ci-smoke.json](evidence/ci-smoke.json), [container-mcp.json](evidence/container-mcp.json) |
| A06 | **pass** | CLI/REST e ambos transportes MCP recuperam o mesmo ID e SHA-256; erros de domínio preservados. [integration.json](evidence/integration.json), [mcp-probe.json](evidence/mcp-probe.json) |
| A07 | **pass** | Acervo e revisão recuperados após reinício e backup restaurado em diretório novo; queda durante inferência produz failed/INTERRUPTED. [recovery.json](evidence/recovery.json) |
| A08 | **pass** | Cancelamento queued/running, cancelamento antes e depois de terminal confirmado, falha de worker e falta de modelo exercitados com processos reais. [integration.json](evidence/integration.json), [edge-cases.json](evidence/edge-cases.json), [recovery.json](evidence/recovery.json) |
| A09 | **pass** | Oito submissões simultâneas idempotentes retornaram um job; payload divergente e revisão concorrente retornaram 409; original intacto. [integration.json](evidence/integration.json) |
| A10 | **pass** | Hash íntegro, adulteração de artefato, fonte ausente e perfil desconhecido distinguem os estados. Cadeia de revisão verificada. [integration.json](evidence/integration.json), [resource-limits.json](evidence/resource-limits.json), [identity-synthetic.json](evidence/identity-synthetic.json) |
| A11 | **pass** | ACL por proprietário, bearer inválido, Host/Origin, traversal, symlink, MIME, consentimento, limite de upload/armazenamento/janela e dependências testados. [integration.json](evidence/integration.json), [resource-limits.json](evidence/resource-limits.json), [identity-synthetic.json](evidence/identity-synthetic.json) |
| A12 | **pass** | Lote com falha explícita e manifesto persistido. Um transcript e um manifesto foram registrados e recuperados no RRS-W real em acervo isolado. [integration.json](evidence/integration.json), [rrsw-consumer.json](evidence/rrsw-consumer.json) |
| A13 | **pass** | Teste C++ legado transportado passou; 7 testes de jobs/histórico e 14 de transcrição/speakers legados passaram; domínio aplicado em novas regressões REST. Studio segue limpo. [source-hashes.json](evidence/source-hashes.json), [legacy-speakers.log](evidence/legacy-speakers.log), [legacy-python-venv.log](evidence/legacy-python-venv.log), [legacy-transcript-speakers.log](evidence/legacy-transcript-speakers.log), [integration.json](evidence/integration.json) |
| A14 | **pass** | RSS, carga de modelo, duas execuções CPU, RTF e WER/CER contra referência humana pública. WER PT e DER não calculados sem anotação; VRAM não aplicável. Sem modelo residente: repetição mede cache de filesystem, não warm ASR residente. [metrics.json](evidence/metrics.json), [installed.json](evidence/installed.json), [toolchain.json](evidence/toolchain.json) |
| A15 | **pass** | Binários instalados e executados em prefixo independente, doctor honesto; contêiner sem rede e sem Studio executou ASR e protocolos. Units systemd fornecidos; nenhum serviço do host foi parado ou ativado. [installed.json](evidence/installed.json), [install.log](evidence/install.log), [container.json](evidence/container.json), [container-verification.log](evidence/container-verification.log) |

## Reprodução

Pré-requisitos e inicialização em [README](../README.md). Configuração real desta máquina está em `local/ssak.json` (ignorada pelo Git), com dados em `var/data`; pesos e runtimes são locais e independentes do Studio. Não usar os tokens de teste fora da verificação.

```bash
cmake --preset release
cmake --build --preset release --parallel 2
ctest --preset release --output-on-failure
export SSAK_DATA="$PWD/var/data"
.venv/bin/python tests/integration.py
.venv/bin/python tests/identity_synthetic.py
.venv/bin/python tests/edge_cases.py
.venv/bin/python tests/recovery.py
.venv/bin/python tests/resource_limits.py
.venv/bin/python scripts/mcp_probe.py "$TRANSCRIPT_ID"
.venv/bin/python scripts/metrics.py
python3 scripts/release_gate.py # deve recusar A04 enquanto bloqueado
```

O consumidor externo é reproduzível com `scripts/rrsw_demo.py --rrsk /path/rrsk --rrsw /path/rrsw`. O script inicia somente seus próprios serviços em portas livres e acervo temporário. O contrato foi conferido no RRS-W `0dbfcba4f8c00274e0063981f3d3b8c0edea68f0`, `src/research.cpp:register_transcript`, e consumido pelo endpoint real `/workbench/transcripts`.

Contêiner independente: construir `deployments/Containerfile.verify`; fornecer código em `/work`, as cinco amostras públicas iniciais em `/work/local/fixtures` e snapshot Whisper local em `/models`, montado somente para leitura. Executar com `--network=none`, `SSAK_CI_MODEL_PATH=/models`, configure/build/CTest e `python scripts/ci_smoke.py`. O log registra GCC 16.2.1, CMake 4.3 e instalação em `/tmp/ssak-installed`.

## Limitações e conclusão do gate

Há 14 critérios pass e um bloqueado. Não criar tag v0.1.0 enquanto A04 não passar. O usuário foi consultado sobre gravações, intervalos e rótulos com consentimento para identificação de pessoas reais. A pipeline e a revisão humana já foram executadas com referências sintéticas, sem anunciar isso como validação biométrica humana.

WER/CER são da amostra inglesa de 22 palavras com referência pública do JFK; não são estimativa geral de acurácia. Não há referência humana independente PT-BR ou anotação temporal suficiente para DER. O perfil não mantém modelos residentes: as duas medições carregam modelo e diferem apenas pelo estado de cache do sistema. Aceleração ROCm e fallback GPU não são anunciados.

A pipeline de CI/CD está versionada e seu smoke equivalente passou localmente e no contêiner. Não existe remoto configurado neste repositório: nenhum workflow foi executado no GitHub, nenhum dado foi enviado e nenhum release foi publicado. O gate automatizado recusa release estável com qualquer estado diferente de pass.
