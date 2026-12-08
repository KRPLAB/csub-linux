# Arquitetura do Projeto

## Visão geral

O projeto é dividido em camadas independentes para facilitar manutenção, testes automatizados e portabilidade entre gerenciadores de arquivos no Linux:

```mermaid
flowchart TD
    Nemo["Nemo 6.x (Menu de contexto)<br/>actions-tree.json + 6 .nemo_action"]
    Helper["integrations/nemo/legendas-nemo.py<br/>(Zenity + notify-send)"]
    CLI["src/main.c (legendas-search)<br/>libcurl (HTTPS-only + fallback auto)"]
    Core["src/core.c (legendas_core)<br/>Hash 64-bit, Idiomas, Selecao, Caminhos"]
    Providers["src/providers.c (legendas_core)<br/>OpenSubtitles REST v1 + SubDL REST v1 (JSON) + Config XDG"]
    Zip["src/zip_extract.c (legendas_core)<br/>zlib + CRC-32 + Anti-Zip-Slip + .srt plano"]
    OS["1. https://api.opensubtitles.com<br/>(moviehash -> query)"]
    SD["2. https://api.subdl.com / dl.subdl.com<br/>(file_name -> film_name)"]

    Nemo --> Helper
    Helper -- "--tsv" --> CLI
    CLI --> Core
    CLI --> Providers
    CLI --> Zip
    CLI -- "HTTPS GET/POST" --> OS
    CLI -- "HTTPS GET" --> SD
```

## Estrutura de diretórios

```text
csub-linux/
├── .clang-format              # Padrao de formatacao C (LLVM, tabs de largura 4)
├── .gitignore                 # Bloqueia build/, docs/api/, binarios de terceiros e videos
├── CMakeLists.txt             # Build C11, alvos e registros do CTest
├── Doxyfile                   # Configuracao para gerar documentacao HTML via Doxygen
├── LICENSE                    # Licenca GNU GPL v3.0
├── README.md                  # Documentacao principal
├── assets/
│   ├── pt-br.svg              # Icone de bandeira (Portugues Brasil) para o submenu do Nemo
│   ├── pt-pt.svg              # Icone de bandeira (Portugues Portugal) para o submenu do Nemo
│   └── eng.svg                # Icone de bandeira (Ingles) para o submenu do Nemo
├── include/
│   ├── legendas_core.h        # API publica do nucleo (hash, idiomas, selecao, caminhos)
│   ├── legendas_providers.h   # API publica dos provedores OpenSubtitles v1, SubDL v1 e config XDG
│   └── legendas_zip.h         # API publica do extrator ZIP seguro e .srt plano (Doxygen)
├── src/
│   ├── core.c                 # Implementacao C11 pura (_FILE_OFFSET_BITS=64)
│   ├── providers.c            # Parsers JSON, limpeza de query, config XDG e builders HTTPS
│   ├── zip_extract.c          # Leitor ZIP (Central Directory + zlib + CRC-32) e gravacao segura
│   └── main.c                 # CLI multi-provedor (auto, opensubtitles, subdl)
├── tools/
│   └── pe_inspect.c           # Utilitario educacional de inspecao estatica de cabecalhos PE
├── integrations/
│   └── nemo/
│       ├── actions/           # 6 arquivos .nemo_action (PT-BR, PT-PT, EN x Best/Top10)
│       ├── legendas-nemo.py   # Interface grafica Zenity + notificacoes desktop
│       └── install-nemo.py    # Instalador/desinstalador idempotente + actions-tree.json
├── tests/
│   ├── test_core.c            # Testes unitarios em C (hash, provedores, ZIP, .srt plano)
│   └── test_nemo.py           # Testes automatizados da integracao Nemo (GLib.KeyFile + stubs)
└── docs/
    ├── ARCHITECTURE.md        # Este documento
    ├── PROTOCOL.md            # Especificacao do hash 64-bit e dos provedores HTTPS publicos
    └── REVERSE-ENGINEERING-GUIDE.md  # Guia educacional de analise estatica no Linux
```

## Decisões de engenharia e segurança

1. **Suporte a arquivos > 4 GB**: `core.c` compila com `_FILE_OFFSET_BITS=64` e usa `fseeko`/`ftello` para garantir cálculo correto em vídeos 1080p/4K.
2. **Núcleo desacoplado de rede**: `legendas_core` não depende de `libcurl`, permitindo testar toda a lógica de hash, builders/parsers JSON e XML e extração ZIP 100% offline e de forma determinística.
3. **Transporte exclusivamente HTTPS**: `main.c` configura `CURLOPT_PROTOCOLS_STR = "https"` e `CURLOPT_REDIR_PROTOCOLS_STR = "https"`, além de validar no parser que links temporários de download começam com `https://`, usando apenas as CAs confiáveis do sistema operacional.
4. **Extrator ZIP endurecido e gravação segura (`src/zip_extract.c`)**:
   - Valida *End of Central Directory*, *Central Directory*, *Local File Header* e **CRC-32** de cada entrada.
   - Bloqueia *Zip Slip* (rejeita `..`, caminhos absolutos, drives `C:`, bytes de controle e NUL embutido).
   - Aplica limites rígidos: 16 MiB por arquivo, 32 MiB totais, 64 entradas por arquivo ZIP.
   - Extrai apenas extensões de legenda permitidas (`.srt`, `.sub`, `.ass`, `.ssa`, `.vtt`, `.smi`, `.idx`, `.sup`), ignorando `.url`, `.jpg` etc.
   - Usa `open(..., O_WRONLY | O_CREAT | O_EXCL, 0644)` para nunca sobrescrever legendas existentes, gerando `<nome>(1).srt`, `<nome>(2).srt`, etc.
5. **Integração Nemo desacoplada via `--tsv`**:
   - Em vez de parsear saída voltada a humanos, `legendas-nemo.py` chama `legendas-search --tsv`, evitando falhas com colchetes, parênteses, espaços ou acentos em nomes de releases.
   - Todas as chamadas a subprocessos passam vetores de argumentos (`shell=False`) e escapam markup Pango (`html.escape`) antes de enviar texto ao Zenity.
   - `install-nemo.py` faz backup `.bak` de `actions-tree.json`, escreve atomicamente via arquivo temporário + `os.replace`, é idempotente e remove apenas os próprios itens em `--uninstall`.
