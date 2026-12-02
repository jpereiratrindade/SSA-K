# Dependências e origem

SSA-K incorpora fontes GPL-3.0 do Sister-Studio, commit
59c1cf674b322f4ff2bc2abad8edbbf518743877. Consulte LICENSE e docs/extraction-map.md.

- cpp-httplib v0.28.0: MIT; header e licença em vendor/. SHA-256 do header:
  9e5cafaa227dad5c10e837990a736cecaff03258f50d37067cedeee1dba5d344.
- nlohmann/json 3.12.0: MIT; pacote do sistema.
- SQLite 3.51.2: domínio público; pacote do sistema.
- OpenSSL 3.5.9: Apache-2.0; pacote do sistema.
- FFmpeg/FFprobe 7/8 conforme instalação: LGPL/GPL conforme build e codecs.
- MCP Python SDK 1.26.0: MIT. Adaptador de protocolo, sem domínio Python.
- Faster-Whisper 1.2.1, CTranslate2 4.6.x: MIT. Perfil CPU int8.
- Transformers: Apache-2.0. Perfil local alternativo herdado; não validado neste ambiente.
- sherpa-onnx: Apache-2.0; runtime opcional, versão registrada pelo helper.
- Pesos Whisper: MIT; pesos de diarização têm licenças próprias, não são
  redistribuídos no repositório. Verificar as licenças presentes no pacote antes
  de distribuir instalação contendo modelos.
- Python transitivos: av, tokenizers, onnxruntime, numpy, huggingface-hub,
  pydantic, starlette, uvicorn, anyio, httpx, jsonschema e cryptography.
  Versões efetivas da demonstração em docs/evidence/python-packages.txt.

Fixtures públicas não são incluídas no Git. CML-TTS (Frederico Oliveira e
colaboradores, CEIA/UFG), gravações ground_truth, CC BY 4.0:
https://github.com/freds0/CML-TTS-Dataset . Não usar variantes YourTTS como
fala humana. JFK: amostra pública do whisper.cpp; proveniência e hashes no
script de preparação. A licença de dados não substitui consentimento para
identificação biométrica de pessoas.
