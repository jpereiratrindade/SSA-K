# Consolidação operacional — v0.1.0-dev

Implementação: `f63a3a59275cca635abc707be64e245fa0b82c1d`; correção inicial
do CI: `a4cdd7c`. Ambos os perfis passaram no
[run remoto da implementação](https://github.com/jpereiratrindade/SSA-K/actions/runs/46928404015). Arquitetura preservada: um daemon C++26, SQLite, subprocessos
de inferência, CLI, REST e ponte do SDK MCP. Nenhum fonte legado vendorizado
foi alterado. Sister-Studio permaneceu limpo no commit `59c1cf6`, com seu
worker original em execução. Não foi criada tag estável.

O artefato remoto foi baixado e inspecionado. Os logs de toolchain
[Release](evidence/consolidation/remote-toolchain-release.log) e
[sanitizers](evidence/consolidation/remote-toolchain-sanitizers.log) comprovam
GCC/runtimes e o probe; o [smoke remoto](evidence/consolidation/remote-ci-smoke.json)
comprova os dois transportes MCP. Os logs completos de CTest de
[Release](evidence/consolidation/remote-ctest-release.log) e
[sanitizers](evidence/consolidation/remote-ctest-sanitizers.log) também estavam
nos artefatos, em `build/PRESET/Testing/Temporary/LastTest.log`. A listagem inicial
com profundidade limitada não os mostrou; a conferência completa confirmou sua
presença. O perfil sanitizers carregava um smoke antigo do checkout. O workflow
foi ajustado para salvar também o output de CTest em caminho explícito, limpar
o smoke antes do job e publicar o pacote/smoke somente pelo perfil Release.
Não se usa um artefato antigo como evidência de novo teste. A
[conferência do run seguinte](evidence/consolidation/ci-artifacts.json) confirmou
os logs explícitos e a separação do pacote/smoke, com os dois perfis aprovados.

## Resultados e limites

| Prioridade | Evidência reproduzível | Resultado |
|---|---|---|
| CI/CD | [CI inicial corrigido](evidence/consolidation/ci-a4cdd7c.json), [CI da implementação](evidence/consolidation/ci-f63a3a5.json) | Instala libasan/libubsan da mesma versão/release do GCC 16; compila e executa probe ASan/UBSan; matriz sem fail-fast; artefato instalável |
| Hardware | [Comparação](evidence/consolidation/hardware.json), [runtime](evidence/consolidation/rocm-runtime.log) | Dispositivo, threads, modelo e precisão configuráveis; CPU preservado; worker ROCm real, sem fallback silencioso |
| Exportações | [CTest Release](evidence/consolidation/release.log), [sanitizers](evidence/consolidation/sanitizers.log), [funcional](evidence/consolidation/functional.json) | TXT integral, agrupamento de voz, estados explícitos, revisão resolvida e original imutável; SRT/VTT preservam texto e avisam sobre alinhamento |
| RRS-W | [Ensaio independente](evidence/consolidation/rrsw-demo.json), [contrato](../contracts/rrsw-handoff-1.schema.json) | Registro individual revisado e coletivo original; recuperação do texto, versão, IDs, hashes, âncoras e fonte verificada no SSA-K |
| Instalação | [systemd real isolado](evidence/consolidation/systemd.json), [host](evidence/consolidation/host-ssak-units.log) | Units instaladas e executadas em systemd de contêiner; Python consistente em ASR/MCP; CLI e ambos os transportes MCP passaram; nenhuma unit SSA-K carregada no host |
| Mídia real | [Fonte brasileira](evidence/consolidation/meeting-source.json), [ensaio](evidence/consolidation/functional.json) | Fala portuguesa, vídeo gravado real e trecho contínuo de reunião brasileira de 30 minutos; integridade e fidelidade da exportação verificadas |

A identificação vocal humana continua **pendente**: não foram fornecidas novas
referências com autorização específica. Não inferimos autorização biométrica da
publicação de uma reunião. Nomes em testes unitários são dados artificiais de
formatação, sem identificação de pessoas reais. O gate A04 original continua
bloqueado; a consolidação não transforma a pré-release em versão estável.

A gravação longa veio da Câmara Municipal de Divinópolis, 26ª Reunião Ordinária
de 13/05/2025. O recorte usa 600–2400 segundos da gravação, sem repetição nem
voz sintética. Arquivo original e derivado ficam somente em `local/`, fora do
Git. Houve tentativa de obter uma gravação da ANS, recusada com HTTP 403;
não se tratou essa tentativa como validação. O áudio público foi utilizado para
transcrição local, não para cadastro vocal. A evidência publica métricas e hashes,
não a mídia nem o texto integral da reunião.

O trecho de 1.800 segundos gerou 4271 segmentos, em 235.083 s de ponta a ponta (ASR 233.960 s, RTF 0.130). O TXT foi comparado byte a byte ao texto integral retornado pelo reconhecedor. Isso verifica preservação e operação, **não** precisão linguística: WER/CER e avaliação humana de omissões, sobreposição e identificação em reuniões longas continuam pendentes. O ensaio longo não habilitou diarização nem identificação; o limite operacional existente continua sendo 1 hora e 50 MiB por mídia.

## CPU, GPU e residência

Amostra pública de 38,75 s, mesmos pesos Whisper base (hashes no relatório),
Transformers 4.57.3, PyTorch 2.9.1/ROCm 7.2.1 e quatro threads. Pesos locais foram
copiados do cache do Studio, sem depender dele durante a inferência. Cada perfil
rodou em um novo contêiner sem rede, identificado pelo hash da imagem.

| Dispositivo / precisão | Primeira execução | Modelo retido, segunda execução | Pico de alocação no dispositivo, primeira execução |
|---|---:|---:|---:|
| cpu / float32 | 34.246 s | 26.454 s | 0.0 MiB |
| cuda:0 / float32 | 21.109 s | 3.743 s | 1569.8 MiB |
| cuda:0 / float16 | 12.316 s | 1.923 s | 932.1 MiB |

Float32 em CPU/GPU permite observar a troca de dispositivo com a mesma precisão.
Float16 é outro perfil, com possível diferença de reconhecimento; hashes dos
textos resultantes foram registrados, sem alegar equivalência de qualidade.
Tempos de inferência incluem carregamento/importações; o relatório também contém
o tempo de contêiner. Estação compartilhada, duas execuções por perfil, sem
reserva exclusiva de GPU: não é uma estimativa estatística de desempenho.

A residência opcional foi avaliada com cache de um modelo no processo do
benchmark (`--benchmark-repeats 2`). O ganho motivaria um próximo incremento,
mas o daemon continua encerrando o worker e liberando o modelo após cada job.
Não adicionamos um segundo servidor de inferência nem um ciclo de vida novo ao
kernel. O perfil CPU small/int8 continua funcional. GPU completo por CLI/REST/MCP
não foi exercitado: a evidência ROCm corresponde ao worker real e à comparação;
a evidência das três interfaces corresponde à CPU. O Python configurado deve
ter PyTorch ROCm e Transformers compatíveis; CTranslate2 não é usado como ROCm.

## Proveniência e interoperabilidade

`format=handoff` é produzido no domínio C++ e tem esquema próprio. Exporta somente
IDs, versões, digests original/selecionado, relação de revisão, hashes dos pesos,
hashes da mídia/PCM, parâmetros, texto, estados de identidade e âncoras temporais.
Não copia nomes de arquivo, caminhos, mídia, embeddings ou registros de referência.
As âncoras de bytes UTF-8 são semiabertas; `null` representa falta de alinhamento,
sem eliminar o segmento temporal. Sugestão não vira confirmação.

O consumidor usa metadados escalares do contrato real do RRS-W: a proveniência
estruturada é uma string JSON. O padrão de uso é `restricted_no_external`, não uma
autorização para enviar o texto a outros serviços. Não há modo para enviar mídia
ou biometria. A recuperação consulta a mesma versão autenticada do SSA-K,
compara a projeção e verifica fonte, PCM, JSON e cadeia de revisões. O teste usa
stores descartáveis e encerra apenas os processos que criou.

Checkout RRS-W observado: `90aa471b230249a0adaebc368293d9f378d8f4ab`;
hashes dos binários executados constam no ensaio. Compatibilidade demonstrada
com essa instância; homologação de outras versões/ambientes permanece com a equipe.
Arquivos originais são necessários para recuperar bytes; hashes não restauram
mídia excluída. [Proveniência da consolidação](evidence/consolidation/provenance.json).

## Reprodução

Depois de compilar em C++26 e preparar o ambiente Python conforme o README,
configure caminhos absolutos de modelos locais e fixtures autorizadas. Downloads
são preparações explícitas; nunca fazem parte do caminho de inferência:

```bash
python3 scripts/prepare_fixtures.py
python3 scripts/prepare_recorded_video.py --download
python3 scripts/prepare_public_meeting.py --download
cmake --build --preset release --parallel 2
ctest --preset release --output-on-failure
cmake --build --preset sanitizers --parallel 2
ctest --preset sanitizers --output-on-failure
.venv/bin/python scripts/consolidation_smoke.py \
  --config /absolute/config.json --diarization-check \
  --long-media local/fixtures/meeting-ptbr-30min.mp3 \
  --rrsk /absolute/rrsk --rrsw /absolute/rrsw \
  --out local/reproduced-functional.json
python3 scripts/benchmark_hardware.py \
  --image IMAGE_WITH_ROCM_RUNTIME --model local/models/whisper-base \
  --media local/fixtures/two-voices.wav --out local/reproduced-hardware.json
cmake --install build/release --prefix "$PWD/local/install-prefix"
python3 scripts/verify_systemd.py --image IMAGE_WITH_SYSTEMD_AND_PYTHON_RUNTIME \
  --package local/install-prefix --model local/models/faster-whisper-small \
  --out local/reproduced-systemd.json
```

O ensaio systemd requer uma imagem local compatível com o binário instalado,
com `/sbin/init` e o venv de dependências em `/opt/ssak-python`; foi usada a imagem
`localhost/ssak-verify:dev`, construída com `deployments/Containerfile.verify`.
O teste copia o ambiente para o caminho instalado e executa as units no
**gerenciador de sistema do contêiner**, não no gerenciador de usuário do host.
Não foi feito enable/start/restart de serviços no host. A primeira verificação
revelou `EnvironmentFile` inválido por aspas; o gerador foi corrigido, e o ensaio
final gerou units novas sem avisos e passou. O instalador recusa sobrescrita e
não chama systemctl; a ativação operacional exige decisão do operador.

Princípios preservados: simples e leve; sempre pronto; sempre incompleto.
Funcionalidade demonstrada hoje, limitações identificadas para evoluir amanhã.

Uma regressão adicional cobre revisões que alteram segmentos ou confirmam voz:
palavras sem timestamp entre segmentos continuam no texto projetado da revisão.
O mapeamento exige correspondência de palavras inteiras; se falhar, a resposta
avisa explicitamente e mantém o original integral disponível no JSON.
O ensaio longo acima corresponde à implementação base `f63a3a5`; a correção de
revisões é coberta por CTest e pelo [ensaio funcional final separado](evidence/consolidation/functional-final.json),
com CLI, REST, MCP stdio/HTTP e registro/recuperação no RRS-W reais.
Esse ensaio registra hashes dos fontes efetivamente executados.


O ensaio funcional final também verifica diarização nativa real na amostra
portuguesa: dois grupos, 15 segmentos, rótulos presentes e todas as palavras
reconhecidas preservadas. Um segmento agrupado omitia de seus timestamps uma
palavra existente no texto completo; o renderer agora alinha palavras inteiras e
inclui a palavra no intervalo/voz adjacentes, com aviso explícito de aproximação.
A regressão cobre ainda o espaço inicial presente nos chunks do Whisper e ausente
no texto completo. Não houve identificação vocal com referências humanas.
