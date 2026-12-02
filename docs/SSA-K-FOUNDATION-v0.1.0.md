---
document_id: SSA-K-FOUNDATION-v0.1.0
project: SSA-K
name: Sister-Studio-Audio-Kernel
kind: foundation_and_implementation_directive
version: 0.1.0
status: proposed_for_implementation
issued_at: 2026-12-02
language: pt-BR
source_repository: https://github.com/jpereiratrindade/sister-studio
source_commit: 59c1cf674b322f4ff2bc2abad8edbbf518743877
target_repository: SSA-K
standard: C++26
principles: [simple_light, always_ready, always_incomplete]
interfaces: [CLI, REST, MCP]
---

# SSA-K — Documento fundador e ordem de implementação

**Destinatários:** equipe de desenvolvimento, Codex, Gemini e agentes colaboradores.  
**Entrega:** SSA-K v0.1.0 independente, operacional e consumível.  
**Natureza:** especificação de implementação, não declaração de funcionalidades já entregues.

## 1. Missão e regras inegociáveis

Construir um kernel especializado em transformar mídia audiovisual em representações textuais estruturadas, rastreáveis, persistentes e consumíveis por outros sistemas. Extrair o conhecimento já materializado no Sister-Studio, não começar outro protótipo de transcrição.

- **Simples e leve:** um núcleo, um serviço, um acervo local e adaptadores pequenos. Sem GUI, orquestrador externo, microsserviços distribuídos, broker, PostgreSQL obrigatório, Kubernetes ou dependência de LLM para transcrever. Medir consumo ocioso e em execução; evitar abstrações sem consumidor real.
- **Sempre pronto:** cada integração deve manter a compilação, os testes e um caminho de uso funcional. O serviço deve iniciar sem carregar modelos gigantes; informar prontidão real dos motores, não somente a saúde do processo. Uma versão publicada deve ser instalável, utilizável e recuperável.
- **Sempre incompleto:** evolução incremental, contratos explícitos e extensíveis, limitações observáveis. Não significa aceitar endpoints vazios, resultados fictícios, dados sem persistência ou tarefas que nunca terminam.
- **C++26 primeiro:** toda lógica de domínio, persistência, controle de jobs, segurança de acesso e contratos de aplicação pertence ao núcleo C++. Python é permitido como adaptador especializado de inferência e, se comprovadamente necessário, como ponte fina de protocolo; nunca como segundo núcleo.
- **Composição Unix:** interfaces pequenas, entrada/saída documentadas, códigos de retorno, JSON UTF-8, logs separados dos resultados, operações componíveis.

A equipe está incumbida de implementar, testar e demonstrar. Não encerrar a tarefa com documento arquitetural, scaffolding ou API simulada. Nenhum componente será anunciado como funcional apenas por compilar.

## 2. Escopo da primeira entrega

Obrigatório: ingestão de áudio e vídeo, seleção da faixa de áudio, normalização, ASR local, segmentação temporal, diarização, identificação mediante referências autorizadas, jobs persistentes, progresso/cancelamento, histórico, revisão humana não destrutiva, exportação TXT/JSON/SRT/VTT, integridade, CLI, REST e MCP. Processamento de um arquivo e de um conjunto explícito de arquivos. Demonstrar um consumidor externo mínimo, preferencialmente RRS-W.

Não pertence ao SSA-K: GUI, síntese/clonagem de voz, música, podcast, edição de vídeo, OCR, análise semântica ou geração de insights. A identificação de interlocutores é uma estimativa, não prova de identidade. A análise de relatos pertence ao RRS-W/LLM; o registro intelectual, ao RRS-K. Nenhuma chamada direta ao RRS-K é necessária ao funcionamento do SSA-K.

Não incluir streaming ao vivo, cluster, treinamento de modelos ou migração em massa de acervo legado como requisito da v0.1.0. Preservar compatibilidade de funcionalidades durante a extração; não alterar o Studio até haver evidência de paridade.

## 3. Extrair antes de reinventar

Baseline de auditoria: commit `59c1cf674b322f4ff2bc2abad8edbbf518743877` do Sister-Studio (mensagem: `feat(voice): support video files in transcription interface`). Confirmar a disponibilidade local, registrar também o HEAD efetivamente usado e inventariar licenças e dependências transitivas. Usar histórico Git ou registrar origem de cada arquivo extraído.

| Fonte no Sister-Studio | Destino/responsabilidade |
|---|---|
| `apps/audio/src/voice_jobs.cpp` | ciclo de vida, histórico, cancelamento e revisão; refatorar armazenamento sem perder invariantes |
| `apps/audio/src/voice_speakers.cpp`, `voice_turns.cpp`, `voice_identity.cpp`, `voice_context.cpp`, `voice_speakers_cli.cpp` | biblioteca de diarização/atribuição, extrair lógica do executável |
| `apps/audio/src/voice_diarization.cpp`, `voice_neural_diarization.cpp`, `voice_reference_features.cpp` | adaptadores nativos sherpa-onnx/Nemotron e extração de referências |
| `apps/audio/src/voice_reference.cpp`, `voice_review.hpp`, `include/sister_audio/voice_speakers.hpp` | avaliar dependências e reaproveitar validações aplicáveis |
| `services/voice/app.py` | extrair normalização, upload, ASR, legendas, reanálise e revisão; remover dependências de síntese/autenticação do Studio do domínio |
| `services/voice/engines/inference_worker.py` | extrair somente ASR Whisper e funções necessárias; worker autônomo, sem importar Qwen/TTS |
| `services/voice/engines/transcription_progress.py`, `hardware.py`, `model_download.py` | adaptar telemetria, seleção de dispositivo e resolução de modelos |
| `scripts/setup_diarization.sh`, `setup_neural_diarization.sh`, `run_voice_worker.sh` | aproveitar instalação e inicialização, sem caminhos fixos do Studio |
| `contracts/transcription_jobs_v1.json`, `contracts/voice_speakers_v1.json` | inventário de contratos legados e mapeamento para SSA-K |
| `apps/audio/tests/VoiceSpeakersTests.cpp`, `services/voice/tests/test_transcription_jobs.py`, `test_transcription_history_cli.py`, `test_transcript_speakers.py` | transportar testes de domínio e regressão; não depender de UI |
| `docs/sister-principles/README.md`, `LICENSE`, `THIRD_PARTY_NOTICES.md` | preservar princípios e obrigações de licenciamento |

Antes de mover código: executar testes legados disponíveis, registrar falhas preexistentes e gerar fixtures autorizadas de referência (ASR, segmentos, revisão e cancelamento). Testar o novo kernel contra os mesmos casos. Separar funções puras de IO, trocar caminhos globais por configuração e interfaces. Não copiar todo `services/voice` nem o banco de perfis de síntese. O Studio continua utilizável durante a transição.

A auditoria inicial deve produzir `docs/extraction-map.md` com origem, SHA, destino, dependências, testes e lacunas. Não gastar uma fase inteira apenas documentando: a primeira fatia deve transcrever mídia real.

## 4. Arquitetura mínima

```text
Sister-Studio / RRS-W / agentes / scripts
                 |
        CLI | REST | MCP
                 |
          ssak application
                 |
  media + jobs + transcripts + reviews + provenance
          |                    |
   SQLite + arquivos      adapters de inferência
                         FFmpeg / Whisper / diarização
```

Um daemon `ssakd` é o único escritor do acervo e proprietário da fila de jobs. `ssak` é um cliente CLI, não um segundo executor. REST e MCP delegam às mesmas operações de aplicação (mesmos validadores, autorização, regras de estado, erros e resultados). Biblioteca `ssak_core` independente de transporte; não disponibilizar um caminho paralelo que contorne as regras. MCP stdio pode ser uma ponte local ao daemon; MCP remoto, quando habilitado, expõe Streamable HTTP em `/mcp` com autenticação compatível com os clientes. Comunicação worker-daemon por Unix Domain Socket privado, protocolo versionado, mensagens limitadas e timeouts. HTTP local por padrão em loopback; nenhum túnel/publicação externa automático.

Dependências propostas: SQLite3, biblioteca JSON existente nlohmann/json, biblioteca HTTP C++ pequena já conhecida pela equipe ou alternativa justificada, SHA-256 via OpenSSL EVP, FFmpeg/FFprobe, runtime de inferência legado. Sem bibliotecas duplicadas para o mesmo propósito. Dependências com versões fixadas e licenças registradas. Usar subprocessos por argv, nunca concatenar shell com entradas externas.

```text
SSA-K/
  CMakeLists.txt  CMakePresets.json  VERSION  README.md  AGENTS.md
  LICENSE  THIRD_PARTY_NOTICES.md  SECURITY.md  CHANGELOG.md
  include/ssak/          # tipos e interfaces públicas
  src/core/              # domínio e aplicação
  src/storage/           # SQLite, arquivos e migrações
  src/media/             # FFmpeg e validação
  src/jobs/              # fila e recuperação
  adapters/              # ASR, diarização, referências
  interfaces/cli/        # ssak
  interfaces/rest/       # ssakd, HTTP
  interfaces/mcp/        # transporte e catálogo de tools
  contracts/             # JSON Schema, OpenAPI, erros
  tests/                 # unit, integration, regression, acceptance
  deployments/           # systemd, Podman opcional
  scripts/               # bootstrap, doctor, smoke, acceptance
  examples/              # consumidor externo
  docs/                  # operação, extração, decisões, evidências
  .github/workflows/     # CI/CD
```

## 5. C++26 como requisito de engenharia

Configurar `CMAKE_CXX_STANDARD 26`, `CMAKE_CXX_STANDARD_REQUIRED ON`, `CMAKE_CXX_EXTENSIONS OFF` e `target_compile_features(... cxx_std_26)`. Não permitir downgrade silencioso para C++20/23. Fixar no CI um conjunto compilador + biblioteca padrão + CMake/Ninja realmente compatível, com versões registradas. Falhar na configuração se o perfil mínimo não compilar. Fornecer preset release, debug e sanitizers; documentar comandos exatos. GCC 16 ou toolchain mais recente validada é candidato, não assumir suporte integral a C++26.

Aplicar recursos modernos onde tragam benefício mensurável:

| Recurso | Aplicação concreta |
|---|---|
| `std::expected<T, Error>`, `[[nodiscard]]` | erros de domínio e operações de IO; origem C++23 |
| `std::jthread`, `std::stop_token` | fila limitada e cancelamento cooperativo; C++20 |
| `std::span`, `std::string_view`, ranges, `std::filesystem`, `std::chrono` | buffers, validação, caminhos e tempos sem cópias desnecessárias |
| `std::variant`, concepts, RAII | estados discriminados, adaptadores pequenos e recursos seguros |
| C++26 `std::inplace_vector` | estruturas pequenas com limite real conhecido; medir e respeitar capacidade |
| C++26 `std::function_ref` | callbacks síncronos sem posse, com lifetime garantido |
| C++26 `std::span::at`, quando disponível | acesso verificado em fronteiras de parsing |
| C++26 reflexão estática e contratos | avaliar em protótipo isolado para metadados/validação interna; usar no núcleo somente se CI, depuração e manutenção demonstrarem vantagem |

Detectar suporte por feature-test macros e provas de compilação (`check_cxx_source_compiles`). Recursos C++26 indisponíveis têm alternativa pequena e explícita quando não forem requisito indispensável. Não simular `std` nem tornar recursos experimentais uma dependência operacional. Contratos da linguagem não substituem validação de dados não confiáveis. Módulos, execução por senders/receivers ou SIMD somente se o ganho e a maturidade forem demonstrados. Priorizar clareza, não coleção de novidades.

## 6. Modelo de dados, armazenamento e integridade

Identificadores UUID gerados pelo serviço, escopo de proprietário autenticado, timestamps UTC RFC 3339 e tempos relativos inteiros em milissegundos. Entidades mínimas:

- `Media`: ID, nome original, hash SHA-256 dos bytes recebidos, MIME detectado, tamanho, duração, faixa escolhida, hash do WAV normalizado e transformação temporal. Original privado enquanto retido; exclusão por política explícita, com estado de disponibilidade.
- `Job`: ID, tipo (transcribe/reanalyze/identify), mídia, parâmetros efetivos, chave de idempotência, estado, fase, timestamps, erro e eventual `transcript_id`.
- `Transcript`: ID, mídia, job, modelo, revisão do modelo quando verificável (senão null), versão do kernel e adaptador, dispositivo, parâmetros, idioma solicitado/detectado, segmentos imutáveis, relação com transcrição predecessora quando aplicável.
- `Segment`: ID estável dentro da transcrição, início/fim, texto literal, grupo vocal local ou null, referência a palavras/timestamps quando disponíveis. Sobreposição de fala pode existir; não forçar segmentos disjuntos. Tempo referenciado à linha temporal da mídia original, preservando atraso da faixa.
- `Review`: ID, versão, autor, timestamp, versão-base, alterações e motivo opcional; não sobrescreve o ASR. Alteração concorrente sobre versão antiga retorna conflito. Identidade sugerida, confirmada ou corrigida é mantida separadamente do agrupamento acústico.

SQLite com foreign keys, transações, migrações versionadas, WAL se apropriado, busy timeout e backup consistente. Arquivos de mídia em diretório privado, sem usar nome enviado como caminho. Escrita temporária no mesmo filesystem, publicação atômica e sincronização adequada; coordenar commit do banco com arquivos por staging e reconciliação após falhas. Nunca anunciar resultado antes de mídia/artefatos e metadados estarem persistidos. Backups incluem banco + objetos; testar restauração.

Hash SHA-256 da fonte e do WAV sobre bytes exatos. Hash do transcript sobre o payload imutável em JSON canônico RFC 8785 UTF-8, excluindo o próprio digest e campos mutáveis; publicar perfil de canonicalização, algoritmo, vetores e testes (usar inteiros para tempos, evitar NaN/Inf e números não interoperáveis). Se um canonicalizador conforme não estiver disponível, definir serialização exata versionada e testada antes de usar hash; não rotular como RFC 8785 uma implementação parcial. A revisão possui digest próprio e vínculo com a base. `verify` distingue íntegro, divergente, indisponível e não verificável; hash não comprova autenticidade, precisão acústica nem autoria humana.

### Exemplo de envelope (ilustrativo, não fixture de teste)

```json
{
  "schema": "ssak.transcript/1.0",
  "transcript_id": "<uuid>",
  "created_at": "2026-12-02T13:15:00Z",
  "source": {"media_id": "<uuid>", "filename": "reuniao.mp4", "sha256": "<hex>", "duration_ms": 120000},
  "processing": {"kernel_version": "0.1.0", "engine": "whisper", "model": "whisper-large-v3-turbo", "model_revision": null, "language": "pt", "diarization": true},
  "segments": [{"segment_id": "seg-000001", "start_ms": 1200, "end_ms": 8400, "speaker_id": "speaker-01", "text": "Texto reconhecido no áudio."}],
  "integrity": {"algorithm": "sha256", "profile": "ssak-transcript-v1", "content_sha256": "<hex>"}
}
```

JSON Schema deve especificar obrigatoriedade, limites, enums, nulabilidade e política de extensões. A identidade dos grupos vocais só vale para aquela execução. Reanalisar diarização pode reutilizar ASR e gera novo transcript relacionado, sem copiar rótulos para novos grupos automaticamente. Exportações indicam revisão aplicada e digest da versão selecionada; JSON original permanece recuperável. TXT para leitura e SRT/VTT para sincronização, nunca a única fonte canônica.

## 7. Execução, mídia e qualidade

Fluxo: `ingest → probe → normalize → ASR → diarize? → identify? → validate → commit → export`. Ingestão por streaming com limite configurável e disco livre verificado; arquivo sem áudio ou corrompido retorna erro específico. Preservar os formatos legados WAV, MP3, WebM, OGG, OGA, FLAC, M4A, MP4, MKV, MOV e AVI, com validação por conteúdo e política de codecs. Seleção de faixa padrão: primeira faixa de áudio; permitir opção explícita e registrar escolha. Não confundir formatos aceitos com garantia de decodificar todo codec.

Fila persistente: `queued → running → completed|failed`, `queued → cancelled`, `running → cancelling → cancelled`. Cancelamento vence a corrida com conclusão se aceito antes do commit; resultado terminal já confirmado não é apagado. Na reinicialização, reconciliar jobs interrompidos, marcar `failed/interrupted` com evidência ou reexecutar somente quando seguro e idempotente; não deixar `running` órfão. Retentativa explícita produz job relacionado. Progresso por fase com total desconhecido representado por null, sem porcentagem inventada. Worker indisponível retorna erro/degradação explícita. Deadline, limite de tentativas e de processamento por janela; nenhum loop infinito.

Whisper local existente é baseline, com CPU obrigatório e ROCm como perfil a validar no hardware AMD disponível. Reusar pesos locais autorizados sem exigir Internet durante inferência. Registrar versões, modelo/revisão, configuração e dispositivo efetivos. Carregamento lazy, cache limitado, concorrência inicial de uma inferência por dispositivo, sem carregar TTS. Política de fallback CPU explícita e registrada; não retornar mock quando modelo ausente. Manter limites atuais de 50 MB e 1h para diarização como perfil de compatibilidade inicial; ampliar apenas com benchmark, limites de recursos e teste. ASR simples também tem limites documentados.

Validar tempos, texto vazio, truncamentos, repetição de frases, segmentos em silêncio, lacunas e possíveis degenerações do decoder. Sinalizar suspeitas sem apagar texto automaticamente; distinguir alerta de erro confirmado. Diarização não garante quantidade exata de pessoas; `expected_speakers` é indicação. Identificação exige referências consentidas e autorizadas, separação entre hipótese e confirmação; não exportar embeddings. Medir WER/CER apenas contra referência humana, DER quando houver anotação temporal adequada, RTF (tempo de processamento/duração da mídia), pico RSS e VRAM, cold/warm start. Sem nota geral inventada ou promessa de acurácia universal.

## 8. Contrato operacional das três interfaces

A operação de submissão recebe `media_id`, `language` (BCP 47 ou `auto`), opções de diarização e identificação, `expected_speakers` opcional, seleção de motor/modelo permitida e chave de idempotência. Repetição da mesma chave pelo mesmo proprietário e mesmo payload devolve o job original; payload diferente gera conflito. A lista é paginada e ordenada. Erro comum: `code`, `message`, `retryable`, `request_id`, detalhes não sensíveis. Cada adaptador mapeia o erro sem perder o código de domínio.

| Operação | CLI `ssak` | REST `/v1` | MCP tools |
|---|---|---|---|
| Saúde e capacidades | `health`, `capabilities` | GET `/health`, `/capabilities` | `ssak_capabilities` |
| Ingestão | `media add FILE` | POST `/media` multipart | `ssak_register_media`* |
| Submissão | `jobs submit MEDIA_ID` | POST `/jobs` → 202 | `ssak_submit_transcription` |
| Consulta de jobs | `jobs list`, `jobs status ID` | GET `/jobs`, `/jobs/{id}` | `ssak_list_jobs`, `ssak_get_job` |
| Cancelamento | `jobs cancel ID` | POST `/jobs/{id}/cancel` | `ssak_cancel_job` |
| Consulta de acervo | `transcripts list`, `transcripts get ID` | GET `/transcripts`, `/transcripts/{id}` | `ssak_list_transcripts`, `ssak_get_transcript` |
| Segmentos | `transcripts segments ID` | GET `/transcripts/{id}/segments` | `ssak_get_segments` |
| Revisão | `transcripts review ID --file FILE` | POST `/transcripts/{id}/reviews` | `ssak_review_transcript` |
| Reanálise/identificação | `transcripts reanalyze ID`, `transcripts identify ID` | POST `/transcripts/{id}/reanalyze`, `/identify` | `ssak_reanalyze`, `ssak_identify` |
| Referências vocais | `references add MEDIA_ID --start-ms N --end-ms N`, `references list` | POST/GET `/references` | `ssak_register_reference`, `ssak_list_references` |
| Exportação | `transcripts export ID --format json` | GET `/transcripts/{id}/export?format=json` | `ssak_export_transcript` |
| Integridade | `transcripts verify ID` | GET `/transcripts/{id}/verify` | `ssak_verify_transcript` |
| Exclusão autorizada | `media delete ID`, `transcripts delete ID`, `references delete ID` | DELETE recursos correspondentes | não expor exclusão a agentes por padrão |

\* MCP local pode registrar arquivo a partir de diretório de importação explicitamente permitido, sem acesso arbitrário a caminhos. Para cliente remoto, usar upload autenticado REST e passar `media_id` existente, ou mecanismo seguro de importação negociado; não aceitar URL arbitrária nem grandes blobs base64 em tools. Documentar o caminho real de entrada. MCP deve implementar negociação de protocolo compatível com o cliente escolhido, descoberta e chamadas de tools, schemas e retorno de erro; validar com cliente MCP independente. Fixar revisão do protocolo e testar stdio e Streamable HTTP; não criar JSON-RPC caseiro sem conformidade. STDOUT exclusivo do protocolo stdio; logs em STDERR.

`ssak transcribe FILE --language pt --diarize --wait --output json` é conveniência que combina ingestão/submissão/espera/recuperação pelo mesmo serviço. Sem `--wait` retorna ID do job. `ssak batch transcribe DIR --language pt --diarize` percorre arquivos elegíveis em ordem estável, cria um job por mídia e devolve manifesto com sucessos/falhas e IDs; não fundir transcrições nem falhar silenciosamente. Não seguir symlinks por padrão. O coletivo pode ser reconstruído pelo manifesto e exportado sem nova inferência. REST/MCP podem submeter individualmente os mesmos IDs.

REST OpenAPI com exemplos reais, códigos 400/401/403/404/409/413/415/422/429/503 quando aplicáveis, 202 para jobs aceitos, `Retry-After` quando pertinente. Não incluir texto sensível em listagens resumidas. CLI suporta JSON estável para scripts, saída humana quando solicitada, códigos documentados (0 sucesso, não zero erro); `--wait` com timeout não cancela automaticamente. MCP retorna IDs em submissões, pagina segmentos e exportações grandes por referência autenticada/partes, sem truncar silenciosamente.

## 9. Segurança e operação

Linux local-first; diretório de dados configurável via XDG ou systemd, permissões privadas (0700/0600), usuário de serviço sem privilégios. Um proprietário técnico local pode ser o padrão, mas proprietário informado pelo cliente nunca é confiável. REST e MCP remoto derivam identidade de credencial validada; ACL em todos os acessos, jobs, mídia, referências, revisões e exports. Token local provisionado em arquivo privado; para exposição externa exigir TLS, autorização MCP interoperável, validação Host/Origin, limites de requisição e configuração explicitamente autorizada. Sem CORS aberto por padrão. Validar traversal, symlinks, MIME, quotas, limites de duração/CPU/RAM, timeouts e subprocessos. Logs sem transcrições, tokens, embeddings ou caminhos privados; métricas operacionais não sensíveis.

Consentimento e finalidade das gravações e referências vocais devem ser respeitados; dados biométricos e relatos podem ser sensíveis. Não transmitir arquivos, embeddings ou transcritos para terceiros sem ação autorizada. Exclusão não é revisão: remover dados e derivados conforme política, respeitar relações e recusar exclusão conflitante ou exigir cascata explícita; documentar tratamento de backup e prazos. Não prometer apagamento físico instantâneo de mídia em SSD. Sem dados pessoais reais em CI.

Entregar `ssak doctor` (ou script equivalente) com checagem de FFmpeg, modelos, CPU/GPU, disco, DB, worker e protocolos. `health` diferencia liveness/readiness e capacidades indisponíveis. Serviço systemd de usuário, reinício controlado, encerramento seguro, logs rotativos, backup/restore documentados; Podman opcional para inferência. Nenhum download surpresa ao iniciar ou transcrever. Instalação de pesos é etapa explícita.

## 10. Sequência obrigatória de implementação

1. **Fatia vertical:** fixar baseline e toolchain; extrair ASR + normalização + controle mínimo de job; persistir resultado; CLI, REST e MCP reais acessando o mesmo serviço desde a primeira fatia. Demonstrar áudio real. Commit testado.
2. **Paridade:** extrair diarização, identificação, revisão e reanálise; preservar regressões e comportamento observado. Vídeo, faixas, atraso temporal, exportação e lote. Commit testado.
3. **Confiabilidade:** integridade, idempotência, recuperação, cancelamento concorrente, segurança de acesso, migrações, backup e restauração. Commit testado.
4. **Consumo externo:** demonstrar cliente mínimo em `examples/` e importar uma transcrição individual e um manifesto coletivo no RRS-W ou em adaptador executável que produza o contrato real aceito por ele. Conferir contrato do RRS-W no repositório antes de alegar integração; se indisponível, registrar bloqueio e não chamar exemplo de integração concluída. Studio continua íntegro; troca do backend somente após paridade e com rollback.
5. **Entrega:** instalação em ambiente limpo, execução com Studio desligado, documentação de operação, artefatos, CI, relatório de evidências. Tag v0.1.0 apenas se todos os critérios obrigatórios forem atendidos; caso contrário usar pré-release e indicar bloqueios.

Marcos futuros: v0.2.x ampliação de evidências e portabilidade; v0.3.x migração efetiva dos consumidores e acervo legado; v0.4.x laboratório comparativo de modelos. Nenhum marco posterga interfaces, integridade básica, persistência, paridade ou proteção de dados necessárias na primeira entrega.

## 11. Aceitação objetiva (gate de release)

Usar fixtures de mídia autorizadas com hashes e referência humana; incluir áudio PT-BR com pelo menos duas vozes e vídeo com áudio atrasado, arquivo sem áudio e entrada inválida. Testes sintéticos/mocks são permitidos em unitários, mas insuficientes para o gate real.

| ID | Evidência exigida |
|---|---|
| A01 | Clone independente, configure/build/test C++26 em ambiente limpo; log de toolchain, sem Studio |
| A02 | Áudio real em CPU com modelo local, JSON/TXT/SRT/VTT válidos e tempos dentro da mídia |
| A03 | Vídeo real, seleção de faixa e preservação de deslocamento temporal; vídeo sem áudio rejeitado |
| A04 | Diarização real, agrupamentos não confundidos com identidade; referência autorizada e revisão separada |
| A05 | CLI, REST e MCP (stdio e HTTP) submetem mídia autorizada e recuperam resultados reais; três caminhos demonstrados por clientes independentes |
| A06 | As três interfaces recuperam o MESMO transcript ID e digest; equivalência de validação/erros; sem exigir igualdade entre inferências independentes |
| A07 | Reinício recupera acervo; job interrompido não fica órfão; backup restaurado em diretório novo |
| A08 | Cancelamento em fila e em execução, corrida cancelamento/commit, falha de worker e ausência de modelo; sem resultado fictício |
| A09 | Idempotência simultânea, conflito de payload e revisão concorrente; original permanece inalterado |
| A10 | Hash verifica dados íntegros e detecta adulteração controlada; ausência de fonte não é sucesso total |
| A11 | Isolamento entre proprietários; traversal, symlink, MIME inválido, quotas e acessos indevidos rejeitados |
| A12 | Lote de arquivos com falha parcial explícita, manifesto recuperável, importação individual e coletiva conforme contrato consumidor |
| A13 | Regressões legadas transportadas e executadas, sem descarte silencioso de funcionalidades |
| A14 | Relatório de RSS/VRAM, tempos cold/warm, RTF, WER/CER e DER quando referência existir; sem inventar métricas |
| A15 | Serviço instalado, doctor/health honestos e exemplo de configuração; Studio desligado durante toda a demonstração autônoma |

Para ROCm: executar teste real na máquina AMD quando disponível e anexar evidência; se indisponível, não anunciar aceleração validada. CPU real é gate obrigatório. Registrar resultados como `pass`, `fail`, `blocked` ou `not_run`; somente `pass` satisfaz gate obrigatório. Não usar checks verdes de mocks para validar inferência real. Rodar sanitizers e testes negativos; CI sem GPU pode usar fixtures pequenas reais em job de integração e teste de GPU em runner autorizado separado.

## 12. Comandos-alvo e entregáveis

Os comandos abaixo definem a experiência exigida, ainda não comandos existentes. Implementar scripts/presets ou documentar equivalentes exatos que possam ser reproduzidos.

```bash
cmake --preset release
cmake --build --preset release
ctest --preset release --output-on-failure
ssak doctor
# Em outro terminal ou via systemd de usuário:
ssakd --config ./ssak.toml
ssak health
ssak transcribe ./fixtures/reuniao.wav --language pt --diarize --wait --output json
ssak jobs list
ssak transcripts list
ssak transcripts export "$TRANSCRIPT_ID" --format json
ssak transcripts verify "$TRANSCRIPT_ID"
ssak batch transcribe ./fixtures/colecao/ --language pt --diarize
```

```bash
# Token e endereço são provisionados no ambiente local; não colocar segredo no Git.
BASE=http://127.0.0.1:8788
curl -fsS -H "Authorization: Bearer $SSAK_TOKEN" "$BASE/v1/capabilities"
curl -fsS -H "Authorization: Bearer $SSAK_TOKEN" \
  -F 'file=@./fixtures/reuniao.wav' "$BASE/v1/media"
# Com MEDIA_ID retornado pelo upload:
curl -fsS -H "Authorization: Bearer $SSAK_TOKEN" \
  -H 'Content-Type: application/json' -H 'Idempotency-Key: demo-001' \
  -d "{\"media_id\":\"$MEDIA_ID\",\"language\":\"pt\",\"diarization\":true}" "$BASE/v1/jobs"
```

Entregar configuração MCP de cliente local (`ssak mcp --stdio` como comando-alvo), exemplo remoto autenticado e teste automatizado por cliente externo. Demonstrar submissão, consulta de job e recuperação de transcript no MCP. Não confundir a exposição REST com um servidor MCP funcional.

Entrega final da equipe: repositório com código, contratos, testes, CI, instruções de instalação e uso, mapa de extração, migrações, exemplos de consumo, `docs/acceptance-report.md` com evidências por A01–A15, versão do commit e comandos reproduzíveis; lista objetiva de limitações e próximos passos. Commits pequenos e rastreáveis; não apagar código do Studio, publicar dados ou alterar infraestrutura sem autorização. O endereço/porta acima são defaults propostos e configuráveis; verificar conflitos antes de instalar.

## 13. Decisões de partida e referências

C++26 e as três interfaces são requisitos do solicitante. SQLite + arquivos, daemon único, HTTP loopback, porta sugerida 8788, protocolo de hash, envelope, fases e ferramentas de desenvolvimento são decisões propostas para reduzir complexidade. Podem ser alteradas somente com justificativa registrada, testes equivalentes e sem reduzir o escopo obrigatório. Não há evidência de execução, benchmark ou migração do SSA-K nesta especificação.

O código do Studio foi consultado no GitHub, não executado. A equipe deve confirmar o mapa em checkout local e dependências, especialmente worker ASR/TTS compartilhado e referências vocais. Não presumir que os contratos atuais do RRS-W já aceitem o envelope proposto; verificar e implementar um adaptador explícito.

Referências técnicas para fixar a toolchain e o protocolo: [GCC — suporte aos padrões C++](https://gcc.gnu.org/projects/cxx-status.html), [GCC 16 — mudanças](https://gcc.gnu.org/gcc-16/changes.html), [MCP — especificação oficial](https://modelcontextprotocol.io/specification), [RFC 8785 — JSON Canonicalization Scheme](https://www.rfc-editor.org/rfc/rfc8785). Usar versões efetivamente suportadas e registrar as escolhidas; não depender de um recurso somente porque consta de um rascunho de padrão.

**Regra de conclusão:** um arquivo real entra; uma transcrição verificável sai; o acervo sobrevive à reinicialização; CLI, REST e MCP conseguem operar o mesmo kernel sem o Sister-Studio. Simples e leve. Sempre pronto. Sempre incompleto — mas utilizável agora.
