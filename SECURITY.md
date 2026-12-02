SSA-K escuta apenas em loopback. Token aleatório local provisionado em arquivo
0600. Credenciais opcionais no config privado mapeiam tokens para proprietários;
a identidade recebida no payload nunca é usada. Não colocar tokens em Git.

Sem CORS; Origin rejeitado e Host validado. MCP HTTP usa o mesmo bearer e delega
ACL ao daemon. Não expor estas portas na rede: TLS e OAuth interoperável para
clientes remotos ainda não fazem parte do perfil validado. Stdio é local.

Upload é lido em streaming e limitado a 50 MiB, com formato validado por conteúdo,
limite de 1 h, fila até 64 jobs por proprietário, deadline de processamento e
limite de saída dos workers. systemd fornece limites de memória, CPU e tarefas.
Não seguir symlinks na CLI nem na importação MCP; importação aceita apenas nome
simples em diretório configurado. Nenhum URL de mídia é aceito.

Acesso administrativo ao backup é restrito ao proprietário técnico local.
Backups contêm dados sensíveis e não incluem credenciais. Proteger diretório e
disco; criptografia em repouso deve ser fornecida pelo sistema operacional.

Referências vocais exigem consentimento declarado, finalidade e autor derivado
da credencial. Esse registro não verifica sozinho a validade jurídica do
consentimento. Matching é hipótese experimental e pode abster-se; confirmação
humana fica na revisão, separada do agrupamento acústico.

Exclusão recusa dependências ativas. Revisões são removidas com seu transcript;
fonte e referências têm exclusão própria. Backups e quarentena são retenção
administrativa e precisam ser removidos pelo operador conforme sua política.
Não há promessa de apagamento físico instantâneo em SSD. Nada é enviado a
terceiros durante inferência. Downloads de dependências/fixtures são comandos
explícitos de preparação.
