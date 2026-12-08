# csub-linux

> Cliente Linux nativo em C11 (com integração opcional ao menu de contexto do **Nemo**) para buscar e baixar legendas por hash de vídeo (OpenSubtitles 64-bit) e nome do release utilizando exclusivamente APIs HTTPS públicas (**OpenSubtitles REST API v1** e **SubDL REST API v1**).

[![Linguagem: C11](https://img.shields.io/badge/C-11-blue.svg)](#compila%C3%A7%C3%A3o-e-testes)
[![Licença: GPL-3.0](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)
[![Plataforma: Linux](https://img.shields.io/badge/Platform-Linux-lightgrey.svg)](#depend%C3%AAncias)

> **Aviso de transparência:** este repositório contém exclusivamente código original em C11/Python, testes automatizados e documentação técnica/educacional. O projeto consome apenas APIs públicas documentadas sobre HTTPS usando as autoridades certificadoras padrão do sistema Linux.

## Demonstração

Exemplo real baixando a melhor legenda em **Português (Brasil)** diretamente pelo menu de contexto do **Nemo** para *Brilho Eterno de uma Mente sem Lembranças (2004)*:

### 1. Menu de contexto no Nemo (3 idiomas + Melhor legenda / Top 10)

![Menu de contexto no Nemo selecionando Melhor legenda em português (Brasil)](docs/images/01-nemo-context-menu.png)

### 2. Busca e download em andamento (Zenity)

![Janela de progresso buscando e baixando a legenda em português (Brasil)](docs/images/02-searching-subtitle.png)

### 3. Legenda `.srt` extraída e renomeada ao lado do vídeo

![Arquivo .srt salvo automaticamente ao lado do .mkv](docs/images/03-subtitle-saved.png)

### 4. Reprodução com a legenda sincronizada

![Filme reproduzindo no VLC com a legenda em português (Brasil)](docs/images/04-vlc-playback.png)

## Recursos

- **Hash OpenSubtitles 64-bit instantâneo**: lê apenas os primeiros 64 KiB, os últimos 64 KiB e o tamanho do arquivo, com suporte completo a vídeos > 4 GiB (`_FILE_OFFSET_BITS=64`).
- **Provedores públicos com fallback automático (`--provider auto`)**:
  1. **OpenSubtitles REST API v1** (`api.opensubtitles.com`) — busca primeiro por `moviehash` 64-bit (sincronia exata) e, se não houver correspondência exata, faz fallback automático para busca textual (`query`) pelo nome limpo do vídeo.
  2. **SubDL REST API v1** (`api.subdl.com` / `dl.subdl.com`) — busca por `file_name` com fallback para `film_name` (ótimo catálogo para filmes, séries e animes).
- **Configuração persistente para CLI e Nemo (`~/.config/csub-linux/config`)**: lê `OPENSUBTITLES_API_KEY`, `OPENSUBTITLES_TOKEN` (opcional) e `SUBDL_API_KEY` tanto de variáveis de ambiente quanto do arquivo XDG (essencial para o menu gráfico do Nemo, que não herda `~/.bashrc`).
- **3 idiomas suportados**:
  - `pt-br` / `br`: Português (Brasil)
  - `pt-pt` / `pt-eu` / `pt`: Português (Portugal)
  - `en` / `eng`: Inglês
- **CLI completa (`legendas-search`)**: `hash`, `best`, `top10`, `download-best`, `download-top10`, seleção `--provider <auto|opensubtitles|subdl>`, além dos modos `--raw` e `--tsv` (para automação/scripts).
- **Extrator ZIP endurecido em C (`zlib`) + salvamento seguro de `.srt` plano**: validação de *Central Directory* e **CRC-32**, proteção contra *Zip Slip*, limites contra *zip bomb*, *allowlist* estrita de extensões de legenda (`.srt`, `.sub`, `.ass`, `.ssa`, `.vtt`, `.smi`, `.idx`, `.sup`) e escrita atômica sem sobrescrever legendas existentes (`<video>(1).srt`, ...).
- **Integração nativa com o Nemo 6.x (Linux Mint / Cinnamon)**: adiciona os 3 submenus no clique direito de arquivos de vídeo (**Português (Brasil)**, **Português (Portugal)** e **Inglês**), cada um com **Melhor legenda** e **Top 10** (interface gráfica com `zenity` e notificações via `notify-send`).
- **Segurança por padrão**: 100% **HTTPS** (incluindo redirecionamentos restritos a HTTPS via `libcurl`) usando apenas as CAs padrão do sistema Linux, sem telemetria e sem dependências proprietárias.

## Dependências

Em Debian / Ubuntu / Linux Mint:

```sh
sudo apt install build-essential cmake pkg-config libcurl4-openssl-dev zlib1g-dev
```

Para a integração com o menu de contexto do Nemo (já pré-instalado no Linux Mint Cinnamon):

```sh
sudo apt install python3 zenity libnotify-bin
```

Opcional, para gerar a documentação HTML da API em C:

```sh
sudo apt install doxygen
```

## Compilação e testes

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure -V
```

*(Para compilar sem o utilitário auxiliar `pe_inspect`, use `-DBUILD_TOOLS=OFF`.)*

## Configuração de chaves de API (gratuitas)

Crie o arquivo `~/.config/csub-linux/config` (funciona tanto na CLI quanto no menu de contexto gráfico do **Nemo**):

```sh
mkdir -p ~/.config/csub-linux
cat <<'EOF' > ~/.config/csub-linux/config
# Chave gratuita em https://www.opensubtitles.com/consumers
OPENSUBTITLES_API_KEY=sua_chave_opensubtitles
# Opcional: token JWT de conta OpenSubtitles para maior cota diaria
# OPENSUBTITLES_TOKEN=seu_token_jwt

# Chave gratuita em https://subdl.com/panel/api
SUBDL_API_KEY=sua_chave_subdl
EOF
```

Você pode configurar apenas uma das chaves ou ambas (no modo padrão `--provider auto`, o cliente prioriza **OpenSubtitles** e usa **SubDL** como fallback). Variáveis de ambiente com o mesmo nome sobrescrevem o arquivo de configuração.

## Uso via linha de comando (CLI)

```sh
# Calcular apenas o hash OpenSubtitles 64-bit (offline)
./build/legendas-search hash "/caminho/video.mkv"

# Buscar sem baixar (padrao: --provider auto)
./build/legendas-search best "/caminho/video.mkv" pt-br
./build/legendas-search top10 "/caminho/video.mkv" pt-pt
./build/legendas-search top10 "/caminho/video.mkv" en

# Inspecionar resposta bruta (JSON) ou saida estruturada (TSV)
./build/legendas-search --raw --provider opensubtitles top10 "/caminho/video.mkv" en
./build/legendas-search --raw --provider subdl top10 "/caminho/video.mkv" pt-br
./build/legendas-search --tsv top10 "/caminho/video.mkv" en

# Baixar e extrair ao lado do video
./build/legendas-search download-best "/caminho/video.mkv" pt-br
./build/legendas-search download-top10 "/caminho/video.mkv" en 1,2

# Baixar para uma pasta especifica
./build/legendas-search --output-dir /tmp/subs download-best "/caminho/video.mkv" en
```

## Integração com o Nemo (menu de contexto)

Após compilar, execute o instalador (idempotente e com backup automático `.bak` de `~/.config/nemo/actions-tree.json`):

```sh
python3 integrations/nemo/install-nemo.py
```

Se o Nemo já estiver aberto, reinicie-o para carregar os 3 submenus:

```sh
nemo --quit && nemo &
```

Para remover tudo (preservando outras ações personalizadas do usuário):

```sh
python3 integrations/nemo/install-nemo.py --uninstall
```

## Documentação da API (Doxygen)

Todos os arquivos `.h` e `.c` (`include/`, `src/`, `tools/` e `tests/`) estão documentados no padrão **Doxygen**. Para gerar a documentação navegável em HTML:

```sh
doxygen Doxyfile
```

A saída será gerada em `docs/api/html/index.html` (ignorada pelo `.gitignore`).

## Documentação técnica e guia de estudo

- [Especificação dos Provedores e Hash 64-bit](docs/PROTOCOL.md) — algoritmo de hash OpenSubtitles 64-bit, mapeamento de idiomas e integração com OpenSubtitles REST API v1 e SubDL REST API v1.
- [Arquitetura do Projeto](docs/ARCHITECTURE.md) — diagrama dos módulos, organização do repositório e invariantes de segurança.
- [Guia Educacional de Análise Estática no Linux](docs/REVERSE-ENGINEERING-GUIDE.md) — guia metodológico sobre inspeção estática segura de binários PE, *jump tables*, falsos positivos em `strings` e auditoria de certificados X.509 com `openssl`.

## Utilitário educacional `pe_inspect`

O projeto inclui `tools/pe_inspect.c`, um leitor em C11 somente leitura de cabeçalhos PE/COFF para fins de estudo e triagem estática no Linux:

```sh
./build/pe_inspect /caminho/arquivo.exe
```

## Créditos

- **Ícones de bandeiras (`assets/pt-br.svg`, `assets/pt-pt.svg`, `assets/eng.svg`)**: fornecidos pelo projeto [flag-icons](https://flagicons.lipis.dev/) (Panayiotis Lipiridis — licença MIT).

## Licença

Distribuído sob a licença **GNU General Public License v3.0 (GPL-3.0)**. Consulte o arquivo [LICENSE](LICENSE) para detalhes.

> Verifique sempre os termos de uso e limites de taxa (*rate limits*) das APIs públicas utilizadas (OpenSubtitles e SubDL) antes de redistribuir builds ou integrar o cliente em serviços de terceiros.
