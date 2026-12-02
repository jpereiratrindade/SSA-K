# Operação local

Um daemon é o escritor exclusivo do acervo; flock impede um segundo escritor.
CLI, REST e as 16 tools MCP usam as mesmas operações de aplicação. MCP stdio e
HTTP usam o SDK oficial 1.26.0, negociado em 2025-11-25 nos testes. A ponte não
executa inferência nem escreve no acervo. O worker ASR troca JSON limitado e
versionado por socketpair AF_UNIX privado; stdout desse subprocesso é o socket,
e stderr fica separado. Modelos carregam somente ao executar um job. O perfil
atual mantém zero modelos residentes entre jobs para limitar memória ociosa;
repetições ainda pagam carregamento do modelo.

Configuração JSON explícita foi escolhida para evitar uma segunda biblioteca
parser apenas para configuração. `ssakd --config FILE.json`, exemplo em
deployments/config.example.json. Sem config, caminho padrão
$HOME/.local/share/ssak. Diretórios privados 0700, arquivos 0600, SQLite WAL com
synchronous=FULL, migrações 1 e 2 e foreign keys. Migrações futuras desconhecidas
impedem abertura. Upload usa streaming, fsync de arquivo e diretório antes do
registro; objetos sem metadados após falha vão para quarentena no próximo
início. Resultado só é anunciado após objetos e transação persistidos.

Não iniciar Studio para usar SSA-K. Usar pesos locais em caminho absoluto. O
perfil CPU testado é Faster-Whisper small int8, sem fallback de GPU. Transformers
Whisper base foi validado no worker em CPU e ROCm 7.2.1/RX 7900 XTX com
a mesma mídia e pesos; o caminho completo CLI/REST/MCP foi exercitado em CPU.
`device`, `precision`, `threads` e `model` são configurações explícitas.
A saúde verifica também a disponibilidade do dispositivo e precisão, sem carregar
os pesos; falhas não acionam fallback. O runtime PyTorch ROCm usa `cuda:N`. Diarização sherpa é um helper nativo extraído; a opção
Nemotron é outro helper nativo e exige runtime/modelo configurado. Ausências
retornam indisponibilidade. expected_speakers é uma indicação. Identificação
exige amostras autorizadas; o matching legado exige duas amostras independentes
por participante e competidores suficientes, podendo abster-se.

Iniciar REST e ponte HTTP em terminais separados, ou instalar os dois units de
usuário fornecidos. A porta 8789 estava ocupada nesta máquina: a demonstração
usa 28789 para a ponte, publicada pelo proxy autenticado `/mcp` em 8788.
Ajustar SSAK_MCP_PORT e mcp_port juntos; verificar portas antes de iniciar.
Nenhum serviço existente é parado nem reconfigurado pela instalação local.

Variáveis do cliente: SSAK_URL, SSAK_DATA ou SSAK_TOKEN, SSAK_PYTHON,
SSAK_MCP_BRIDGE. `ssak doctor` consulta estado de FFmpeg, worker, pesos, DB e
espaço. Liveness e readiness têm significados distintos. Readiness verifica
importação do runtime sem carregar modelo; inferência real é validada pelos
smokes, não pela saúde sozinha. Modelos corrompidos podem falhar na execução.

`ssak backup NAME` gera data/backups/NAME com cópia consistente do SQLite e
objetos, concluída por complete.json; só o proprietário técnico local pode
pedir. Restaurar com daemon parado: copiar ssak.sqlite e objects para diretório
novo 0700, apontar data_dir e iniciar. Um novo token local é provisionado; os
owners dos registros continuam preservados. Não copiar WAL ao restaurar backup
consistente. tests/recovery.py prova restauração e recuperação de job interrompido.
Backups não copiam modelos, ambiente Python, configuração nem credenciais.

Jobs interrompidos ficam failed/INTERRUPTED, sem repetição automática. Retry
explícito cria job relacionado. Cancelamento aceito antes da transação de commit
prevalece; terminais confirmados permanecem. --wait tem timeout próprio e não
cancela o job. Progresso por fase usa null quando total é desconhecido. Limites:
até 50 MiB (limite reduzível por max_media_bytes) e 1 h por mídia,
1 GiB de fontes por proprietário (max_owner_bytes), 240 jobs por hora por
proprietário (max_jobs_hour), 64 jobs pendentes, 1800 s por job
(configurável, orçamento compartilhado por todos os subprocessos), 16 MiB de resposta de inferência, uma inferência simultânea.
O unit systemd acrescenta MemoryMax=4G, CPUQuota=400%, TasksMax=128; journald
fornece rotação conforme política do host. Não registrar texto nem tokens.

Exclusão de transcript remove revisões/artefatos; fontes e referências são
recursos separados. Dependências recusam exclusão conflitante. Histórico de job
terminal pode continuar apontando para recurso excluído, como referência de
histórico; consultar retorna 404. Backups e quarentena exigem retenção própria.

CLI: código 0 sucesso; 1 erro; 2 lote com falha parcial. JSON em stdout, erros em
stderr, exportação em bytes UTF-8. Lote processa arquivos regulares em ordem de
nome, sem symlinks; conteúdo inválido gera falha explícita. --manifest FILE
persiste o resultado e permite consumo posterior sem inferência.

Consumidor RRS-W real: examples/rrsw_consumer.py produz filename .txt,
text_utf8, registered_by, record_id e metadados de proveniência para
POST /workbench/transcripts. A projeção nativa `format=handoff` permite somente
identificadores, hashes, parâmetros, texto, estados de identidade e âncoras.
Não inclui mídia, caminhos, embeddings ou cadastros de referência.
O padrão `restricted_no_external` impede tratar este registro como autorização
para análise externa. A escolha explícita de destino autoriza o envio do texto;
o consumidor não possui opção de transferência de mídia ou biometria. O exemplo é externo
ao kernel e não chama RRS-K. scripts/rrsw_demo.py inicia RRS-W e seu RRS-K em
armazenamento temporário isolado, registra um transcript e um manifesto, consulta
o acervo e encerra seus próprios processos. Nenhum acervo existente é alterado.


O TXT usa o texto integral reconhecido no original, inclusive palavras sem
intervalo temporal, e agrupa segmentos por interlocutor quando alinháveis.
Revisões aplicam as alterações aos intervalos de texto alinháveis do original,
preservando palavras sem timestamp entre segmentos. Se esse mapeamento falhar,
a exportação da revisão usa os segmentos e avisa; o texto original integral
continua no JSON imutável. Texto explicitamente substituído não é reintroduzido.
Sugestões aparecem como não confirmadas; confirmação exige revisão autenticada.
O alinhamento acompanha palavras inteiras, incluindo separadores iniciais
removidos pelo texto completo e palavras sem timestamp dentro de um segmento
agrupado. Estas últimas mantêm o intervalo e a voz adjacentes, com aviso explícito
`UNTIMED_WORDS_INCLUDED_WITH_ADJACENT_SEGMENT_TIMING_AND_VOICE`; não recebem
novas âncoras precisas nem confirmação automática de identidade.
Se o alinhamento falhar, TXT preserva o original e emite aviso em vez de
atribuir texto à voz errada. SRT/VTT usam uma legenda abrangente com o texto
integral e aviso, sem atribuição vocal, nesse caso. Sem âncoras disponíveis,
a resposta avisa para usar TXT/JSON. O JSON original permanece imutável.
`version=-1` resolve a revisão atual e retorna seu número real no envelope.

O handoff usa offsets de bytes UTF-8 semiabertos (`[start,end)`) no TXT exato;
`null` indica ausência de correspondência literal. Tempos continuam disponíveis
em `start_ms/end_ms`, no relógio da fonte, incluindo o offset do áudio.
`ssak://transcripts/ID?version=N#segment=SEG` é um identificador lógico:
a recuperação usa o endpoint autenticado configurado, sem abrir URI arbitrária.
O consumidor grava a proveniência estruturada como uma string de metadados,
conforme o contrato escalar atual do RRS-W. `--recover-record ID --rrsw-url URL`
consulta o registro, recupera a mesma versão no SSA-K e compara texto, projeção,
hashes e verificação dos objetos locais. Exclusão da fonte resulta em falha
explícita de verificação; o hash sozinho não recupera bytes apagados.

O gerador `ssak-install-runtime` usa por padrão `PREFIX/share/ssak/venv` tanto
na configuração ASR quanto na unit MCP. Gera um `runtime.env` comum para alinhar
portas e diretório de dados; não cria tokens publicados e não ativa serviços.
A validação em `scripts/verify_systemd.py` inicia somente um systemd dentro de
contêiner descartável, sem alterar o gerenciador do host. As units foram
executadas nesse gerenciador de sistema; a ativação no systemd de usuário do
host permanece uma decisão do operador, não foi realizada.
