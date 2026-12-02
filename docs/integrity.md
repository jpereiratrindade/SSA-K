# Perfil de integridade ssak-json-v1

SHA-256 via OpenSSL EVP. Perfil próprio; não é anunciado como RFC 8785.
A biblioteca fixada é nlohmann/json 3.12.0, com objeto padrão ordenado por chave.
Serialização exata: `dump(-1, ' ', false, error_handler_t::strict)`, UTF-8, sem
BOM, sem whitespace externo nem newline final. Strings mantêm Unicode e usam
os escapes dessa versão; arrays preservam ordem. NaN/Inf são rejeitados antes
da serialização. Tempos públicos são inteiros em milissegundos; o bloco legado
ASR mantém segundos finitos e telemetria numérica da inferência.

O digest do transcript cobre todo o payload imutável, removendo somente o
membro `integrity` da raiz. O digest da revisão cobre o registro completo da
revisão, também excluindo somente seu `integrity`. `base_digest` referencia o
ASR original na versão 1 e o digest da revisão anterior nas demais versões.
A seleção de revisão é uma projeção com `selected_review`; nunca confundir o
digest do original com digest da projeção. Exportações retornam versão, digest
selecionado e SHA-256 dos bytes exportados. TXT/SRT/VTT brutos na CLI usam o
mesmo conteúdo do envelope REST.

Vetores em contracts/canonical-vectors.json, executados por core_tests. O hash
sobre bytes exatos da fonte, WAV normalizado e artefato JSON também é verificado.
`verify` retorna intact, divergent ou unavailable; nenhum arquivo ausente vale
como verificação completa. A cadeia de revisões também é verificada. Perfil ou
algoritmo desconhecido deve ser tratado pelo consumidor como não verificável.

Hashes detectam divergência, não autenticam uma pessoa e não medem a qualidade
do reconhecimento. Um atacante com controle do banco e dos objetos pode
reescrever também os hashes. Assinatura externa não integra este perfil.
