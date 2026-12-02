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
Whisper preserva uma opção local, mas não foi validado com pesos neste ambiente.
ROCm não foi validado. Diarização sherpa é um helper nativo extraído; a opção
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
text_utf8 e registered_by para POST /workbench/transcripts. O exemplo é externo
ao kernel e não chama RRS-K. scripts/rrsw_demo.py inicia RRS-W e seu RRS-K em
armazenamento temporário isolado, registra um transcript e um manifesto, consulta
o acervo e encerra seus próprios processos. Nenhum acervo existente é alterado.
