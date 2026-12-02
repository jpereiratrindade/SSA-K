# Extração e baseline

Fonte: https://github.com/jpereiratrindade/sister-studio
Baseline e HEAD observado: `59c1cf674b322f4ff2bc2abad8edbbf518743877`.
Checkout original limpo antes da auditoria; nenhuma alteração no Studio.

| Origem | Destino | Reutilização / dependências / teste |
|---|---|---|
| apps/audio/src/voice_speakers.cpp | vendor/sister/src | Integral, agrupamento e matching; JSON + voice_quality |
| voice_turns.cpp, voice_identity.cpp, voice_context.cpp | vendor/sister/src | Integral; alinhamento, abstenção de identidade, contexto |
| voice_quality.cpp e headers | vendor/sister | Integral; suporte ao domínio legado |
| voice_diarization.cpp, voice_reference_features.cpp | vendor/sister/src | Integral; helpers sherpa-onnx opcionais, configurados explicitamente |
| apps/audio/tests/VoiceSpeakersTests.cpp | tests/regression | Integral; executável legacy_speakers_tests |
| services/voice/engines/inference_worker.py:317–346,506–574 | adapters/asr_worker.py | Extração adaptada: Whisper, CPU, timestamps e métricas. Sem TTS. Transformers local suportado; Faster-Whisper é perfil adicional explícito para os pesos locais CTranslate2 |
| services/voice/app.py:normalizar_amostra_voz | src/core.cpp:execute | Política FFmpeg adaptada a faixa explícita, mono/16k PCM; offset preservado nos segmentos |
| apps/audio/src/voice_jobs.cpp | src/core.cpp | Invariantes de estados/revisão avaliadas; armazenamento substituído por transações SQLite. Implementação nova, não cópia do armazenamento legado |
| contracts/transcription_jobs_v1.json, voice_speakers_v1.json | contracts + domínio extraído | Estados e separação agrupamento/identificação mantidos; envelope SSA-K versionado |
| LICENSE | LICENSE | GPL-3.0 preservada |

Os arquivos C++ em vendor/sister são cópias byte a byte. `scripts/audit_sources.py`
compara os hashes com um checkout informado. Não há links de runtime para o Studio.
Os modelos e runtime de diarização usados na demonstração foram copiados para
`local/`, que é privado e ignorado pelo Git; a instalação copia suas bibliotecas.

Regressões antes da extração: build independente do módulo legado em
`local/legacy-build`, teste de speakers passou. Sete testes Python de transcrição
passaram no venv do Studio (`docs/evidence/legacy-python-venv.log`). A execução
inicial no Python do sistema falhou por falta de soundfile, registrada em
`legacy-python.log`. Os testes de servidor completo legados que importam TTS e
banco do Studio não são confundidos com testes independentes do SSA-K.

Nemotron também foi extraído integralmente em voice_neural_diarization.cpp e
validado com model.gguf local; evidência em docs/evidence/nemotron.json.

Consolidação operacional: o worker Transformers local foi medido em CPU e ROCm
7.2.1/RX 7900 XTX. Reutiliza o carregamento lazy e batch_size=1 do
`inference_worker.py`, e a experiência de seleção de threads/precisão de
`services/voice/engines/hardware.py` no mesmo commit `59c1cf6`. A detecção
adaptada consulta `torch.version.hip`, em vez de inferir ROCm pelo nome Radeon.
Não copia recomendações de TTS, não modifica o Studio nem usa seu serviço
em execução. Pesos foram copiados para `local/`; o benchmark usa uma nova
instância da imagem já disponível, por ID imutável. O cache de um modelo é
limitado ao processo de benchmark explícito, sem ampliar o ciclo de vida do
daemon. Fonte técnica: https://docs.pytorch.org/docs/stable/notes/hip.html.

Lacunas de paridade: perfil GPU completo por REST ainda não exercitado;
identificação real exige referências com autorização específica; comparar
qualidade acústica com referência humana PT-BR ainda é pendente. Não substituir
o backend do Studio com esta pré-release.
