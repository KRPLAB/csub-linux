# Especificação do Hash e Provedores Públicos

Documentação técnica do algoritmo de hash e das APIs públicas HTTPS consumidas pelo `csub-linux`.

## 1. Cálculo do hash do vídeo

Algoritmo público **OpenSubtitles / MPC 64-bit hash**:

1. Inicializa `uint64_t hash = file_size`.
2. Lê os primeiros `65536` bytes (`64 KiB`) do arquivo como `8192` inteiros `uint64_t` *little-endian* e soma cada bloco em `hash` (aritmética módulo $2^{64}$).
3. Se `file_size >= 65536`, posiciona em `file_size - 65536`, lê os últimos `65536` bytes como `8192` inteiros `uint64_t` *little-endian* e soma cada bloco em `hash`.
4. Formata `hash` como 16 dígitos hexadecimais minúsculos com zeros à esquerda (`%016llx`), por exemplo: `8e245d9679d31e12`.

Vantagem: o vídeo inteiro nunca é lido nem enviado pela rede; apenas 128 KiB são processados localmente em milissegundos, permitindo identificar com precisão o release exato mesmo em arquivos > 4 GiB.

## 2. Mapeamento de idiomas por provedor

| Idioma | Aliases na CLI | OpenSubtitles (`languages`) | SubDL (`languages`) |
| --- | --- | --- | --- |
| Português (Brasil) | `pt-br`, `pt_br`, `ptbr`, `br` | `pt-br` | `BR_PT` |
| Português (Portugal) | `pt-pt`, `pt_pt`, `ptpt`, `pt-eu`, `pt_eu`, `pt` | `pt-pt` | `PT` |
| Inglês | `en`, `eng`, `en-us`, `en_us` | `en` | `EN` |

## 3. Configuração de credenciais

As credenciais podem ser definidas por variáveis de ambiente ou no arquivo XDG `~/.config/csub-linux/config` (`$XDG_CONFIG_HOME/csub-linux/config`), com precedência das variáveis de ambiente:

```ini
OPENSUBTITLES_API_KEY=...
OPENSUBTITLES_TOKEN=...   # opcional (JWT de conta autenticada)
SUBDL_API_KEY=...
```

## 4. Cadeia de prioridade (`--provider auto`)

Todas as requisições são restritas estritamente a **HTTPS** (`CURLOPT_PROTOCOLS_STR = "https"` e `CURLOPT_REDIR_PROTOCOLS_STR = "https"`), utilizando apenas o repositório de CAs confiáveis do sistema Linux.

### 4.1. OpenSubtitles REST API v1 (`api.opensubtitles.com`)

Tentado primeiro quando `OPENSUBTITLES_API_KEY` está configurada (ou diretamente com `--provider opensubtitles`).

- **Busca exata por hash** (parâmetros ordenados alfabeticamente para evitar redirecionamentos 301):
  ```text
  GET https://api.opensubtitles.com/api/v1/subtitles?languages=<pt-br|pt-pt|en>&moviehash=<hex16>
  ```
- **Fallback automático por nome** (quando `moviehash` retorna `data: []`):
  ```text
  GET https://api.opensubtitles.com/api/v1/subtitles?languages=<pt-br|pt-pt|en>&query=<urlenc(titulo_limpo)>
  ```
  Cabeçalhos: `Api-Key`, `User-Agent`, `Accept: application/json`.
  Extrai até 10 itens de `data[]`, lendo `attributes.files[0].file_id`, `attributes.files[0].file_name` (fallback `attributes.release`) e `attributes.upload_date` (`YYYY-MM-DD`).

- **Solicitação de link de download**:
  ```text
  POST https://api.opensubtitles.com/api/v1/download
  Content-Type: application/json
  {"file_id": <inteiro>}
  ```
  Cabeçalhos: `Api-Key`, `Accept: application/json`, `Content-Type: application/json` e, opcionalmente, `Authorization: Bearer <OPENSUBTITLES_TOKEN>`.
  O parser exige que o campo `link` retornado comece com `https://` antes de baixar o arquivo `.srt` (salvo atomicamente por `save_plain_subtitle_file()`).

### 4.2. SubDL REST API v1 (`api.subdl.com` + `dl.subdl.com`)

Usado como alternativa/fallback no modo `auto` quando `SUBDL_API_KEY` está configurada (ou diretamente com `--provider subdl`).

- **Busca primária por nome do arquivo**:
  ```text
  GET https://api.subdl.com/api/v1/subtitles?api_key=<KEY>&file_name=<urlenc(video_stem)>&languages=<BR_PT|PT|EN>
  ```
- **Fallback automático por título limpo** (quando `file_name` retorna `subtitles: []`):
  ```text
  GET https://api.subdl.com/api/v1/subtitles?api_key=<KEY>&film_name=<urlenc(titulo_limpo)>&languages=<BR_PT|PT|EN>
  ```
  Extrai até 10 itens de `subtitles[]`, validando o caminho relativo `url` (ex.: `/subtitle/3197651-3213944.zip`, sem `..` nem caracteres inseguros), `release_name` (fallback `name`) e `date`.

- **Download**:
  ```text
  GET https://dl.subdl.com<url>
  ```
  Com cabeçalho `x-api-key: <SUBDL_API_KEY>`. Arquivos `.zip` são validados e extraídos por `zip_extract.c` (verificação de CRC-32 + proteção anti-*Zip Slip*).
