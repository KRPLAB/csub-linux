/**
 * @file legendas_providers.h
 * @brief Provedores publicos de legendas (OpenSubtitles REST v1 e SubDL v1) e configuracao XDG.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * @details
 * Permite buscar e baixar legendas via APIs publicas sobre HTTPS com cadeia
 * de prioridade configuravel (`auto`: OpenSubtitles REST v1 -> SubDL REST v1).
 * No OpenSubtitles, prioriza correspondencia exata por hash 64-bit (`moviehash`)
 * com fallback automatico para busca textual (`query`). No SubDL, consulta por
 * `file_name` com fallback para `film_name`.
 *
 * Todas as funcoes sao puras em C11 (sem dependencia de rede) e utilizam
 * exclusivamente endpoints HTTPS publicos.
 *
 * @defgroup csub_providers Provedores de Legendas (OpenSubtitles e SubDL)
 * @{
 */

#ifndef LEGENDAS_PROVIDERS_H
#define LEGENDAS_PROVIDERS_H

#include "legendas_core.h"

#include <stddef.h>

/**
 * @brief Provedores publicos de legendas suportados pelo cliente.
 */
typedef enum {
    PROVIDER_AUTO,          /**< Cadeia prioritaria: OpenSubtitles REST v1 -> SubDL REST v1. */
    PROVIDER_OPENSUBTITLES, /**< OpenSubtitles REST API v1 (`api.opensubtitles.com`). */
    PROVIDER_SUBDL          /**< SubDL REST API v1 (`api.subdl.com` + `dl.subdl.com`). */
} SubtitleProvider;

/**
 * @brief Credenciais de API carregadas de variaveis de ambiente ou `~/.config/csub-linux/config`.
 */
typedef struct {
    char opensubtitles_api_key[256]; /**< Chave `OPENSUBTITLES_API_KEY`. */
    char opensubtitles_token[1024];  /**< Token JWT opcional `OPENSUBTITLES_TOKEN`. */
    char subdl_api_key[256];         /**< Chave `SUBDL_API_KEY`. */
} ProviderConfig;

/**
 * @brief Converte o nome textual de um provedor (`auto`, `opensubtitles`, `subdl`).
 *
 * @param[in]  value    Texto informado via `--provider`.
 * @param[out] provider Recebe o valor `SubtitleProvider` correspondente.
 * @return `1` se reconhecido; `0` caso contrario.
 */
int parse_provider_name(const char *value, SubtitleProvider *provider);

/**
 * @brief Retorna o identificador canonico textual de um provedor.
 *
 * @param[in] provider Valor `SubtitleProvider`.
 * @return String constante (`"auto"`, `"opensubtitles"`, `"subdl"`).
 */
const char *provider_display_name(SubtitleProvider provider);

/**
 * @brief Carrega credenciais de um arquivo `KEY=VALUE` (ignorando comentarios `#` e aspas).
 *
 * @details
 * Preenche apenas os campos de `cfg` que ainda estiverem vazios, permitindo
 * aplicar variaveis de ambiente com precedencia sobre o arquivo de configuracao.
 *
 * @param[in]     path Caminho do arquivo de configuracao (ex.: `~/.config/csub-linux/config`).
 * @param[in,out] cfg  Estrutura `ProviderConfig` a complementar.
 * @return `1` se o arquivo foi aberto e lido; `0` se nao existir ou falhar abertura.
 */
int load_provider_config_file(const char *path, ProviderConfig *cfg);

/**
 * @brief Carrega credenciais de ambiente (`OPENSUBTITLES_API_KEY`, `OPENSUBTITLES_TOKEN`, `SUBDL_API_KEY`)
 *        e complementa campos ausentes a partir de `$XDG_CONFIG_HOME/csub-linux/config` ou `~/.config/csub-linux/config`.
 *
 * @param[out] cfg Estrutura preenchida (zerada antes do carregamento).
 */
void load_provider_config(ProviderConfig *cfg);

/**
 * @brief Extrai uma consulta textual limpa a partir do nome base (stem) de um arquivo de video.
 *
 * @details
 * Remove tags entre `(...)`, `[...]` e `{...}`, substitui `.` e `_` por espacos
 * e colapsa espacos repetidos (ex.: `"(G_P) Berserk 03 (1080p)(8C6A0A1D)"` -> `"Berserk 03"`).
 * Caso a limpeza resulte em string vazia, preserva o `video_stem` normalizado.
 *
 * @param[in]  video_stem  Nome base do video sem extensao.
 * @param[out] query_out   Buffer de destino terminado em NUL.
 * @param[in]  query_size  Capacidade de `query_out` em bytes.
 * @return `1` em caso de sucesso; `0` se invalido ou sem espaco.
 */
int clean_video_search_query(const char *video_stem, char *query_out, size_t query_size);

/**
 * @brief Aplica percent-encoding RFC 3986 a um parametro de query string URL.
 *
 * @param[in]  input       Texto UTF-8 de entrada.
 * @param[out] output      Buffer de destino terminado em NUL.
 * @param[in]  output_size Capacidade de `output` em bytes.
 * @return `1` em caso de sucesso; `0` se faltar espaco ou entrada nula.
 */
int url_encode_query_param(const char *input, char *output, size_t output_size);

/**
 * @brief Mapeia `LEGENDAS_LANG_*` para o codigo ISO aceito pela API v1 do OpenSubtitles.
 *
 * @param[in] language_code Identificador de idioma (`LEGENDAS_LANG_*`).
 * @return `"pt-br"`, `"pt-pt"`, `"en"`, ou `NULL` se nao suportado.
 */
const char *opensubtitles_language_code(unsigned int language_code);

/**
 * @brief Mapeia `LEGENDAS_LANG_*` para o codigo de idioma aceito pela API v1 do SubDL.
 *
 * @param[in] language_code Identificador de idioma (`LEGENDAS_LANG_*`).
 * @return `"BR_PT"`, `"PT"`, `"EN"`, ou `NULL` se nao suportado.
 */
const char *subdl_language_code(unsigned int language_code);

/**
 * @brief Constroi a URL HTTPS de busca por `moviehash` na OpenSubtitles REST API v1.
 *
 * @details
 * Ordena os parametros em ordem alfabetica (`languages=...&moviehash=...`)
 * conforme exigido pelo gateway da API v1 do OpenSubtitles para evitar redirecionamentos.
 *
 * @param[in]  hash_hex16    Hash OpenSubtitles em exatamente 16 digitos hexadecimais.
 * @param[in]  language_code Identificador do idioma (`LEGENDAS_LANG_*`).
 * @param[out] url_output    Buffer de destino para a URL HTTPS.
 * @param[in]  url_size      Capacidade de `url_output` em bytes.
 * @return `1` em caso de sucesso; `0` se hash/idioma for invalido ou faltar espaco.
 */
int build_opensubtitles_search_url(
    const char *hash_hex16,
    unsigned int language_code,
    char *url_output,
    size_t url_size);

/**
 * @brief Constroi a URL HTTPS de busca textual (`query`) na OpenSubtitles REST API v1.
 *
 * @details
 * Usada como fallback quando `moviehash` nao encontra correspondencia exata.
 * Parametros ordenados alfabeticamente (`languages=...&query=...`).
 *
 * @param[in]  query         Texto de busca (ex.: titulo/episodio limpo).
 * @param[in]  language_code Identificador do idioma (`LEGENDAS_LANG_*`).
 * @param[out] url_output    Buffer de destino para a URL HTTPS.
 * @param[in]  url_size      Capacidade de `url_output` em bytes.
 * @return `1` em caso de sucesso; `0` se `query`/idioma for invalido ou faltar espaco.
 */
int build_opensubtitles_query_url(
    const char *query,
    unsigned int language_code,
    char *url_output,
    size_t url_size);

/**
 * @brief Constroi a URL HTTPS e o corpo JSON de `POST /api/v1/download` no OpenSubtitles.
 *
 * @param[in]  file_id     Identificador numerico `file_id` (somente digitos decimais).
 * @param[out] url_output  Buffer de destino para a URL HTTPS.
 * @param[in]  url_size    Capacidade de `url_output` em bytes.
 * @param[out] body_output Buffer de destino para o corpo JSON (`{"file_id":...}`).
 * @param[in]  body_size   Capacidade de `body_output` em bytes.
 * @return `1` em caso de sucesso; `0` se `file_id` for invalido ou faltar espaco.
 */
int build_opensubtitles_download_request(
    const char *file_id,
    char *url_output,
    size_t url_size,
    char *body_output,
    size_t body_size);

/**
 * @brief Interpreta o JSON retornado por `GET /api/v1/subtitles` no OpenSubtitles.
 *
 * @param[in]  json_response Corpo JSON da resposta HTTP.
 * @param[out] entries       Opcional; vetor que recebe as legendas extraidas.
 * @param[in]  max_entries   Capacidade maxima do vetor `entries`.
 * @param[out] out_count     Opcional; quantidade de legendas validas extraidas.
 * @return `PARSE_OK`, `PARSE_NOT_FOUND`, `PARSE_EMPTY` ou `PARSE_UNRECOGNIZED`.
 */
ParseStatus parse_opensubtitles_search_response(
    const char *json_response,
    SubtitleEntry *entries,
    size_t max_entries,
    size_t *out_count);

/**
 * @brief Extrai a URL temporaria (`link`) e nome sugerido (`file_name`) de `POST /api/v1/download`.
 *
 * @param[in]  json_response Corpo JSON retornado por `/api/v1/download`.
 * @param[out] link_output   Buffer de destino para a URL HTTPS de download.
 * @param[in]  link_size     Capacidade de `link_output` em bytes.
 * @param[out] name_output   Opcional; buffer que recebe `file_name` (pode ficar vazio).
 * @param[in]  name_size     Capacidade de `name_output` em bytes.
 * @return `1` se um link HTTPS valido foi extraido; `0` caso contrario.
 */
int parse_opensubtitles_download_response(
    const char *json_response,
    char *link_output,
    size_t link_size,
    char *name_output,
    size_t name_size);

/**
 * @brief Constroi a URL HTTPS de busca na API v1 do SubDL (`file_name` ou `film_name`).
 *
 * @param[in]  api_key        Chave de API do SubDL (`SUBDL_API_KEY`).
 * @param[in]  search_text    Nome de arquivo ou titulo do filme/serie.
 * @param[in]  use_film_name  Se `0`, usa `file_name=`; se diferente de zero, usa `film_name=`.
 * @param[in]  language_code  Identificador do idioma (`LEGENDAS_LANG_*`).
 * @param[out] url_output     Buffer de destino para a URL HTTPS.
 * @param[in]  url_size       Capacidade de `url_output` em bytes.
 * @return `1` em caso de sucesso; `0` se parametros forem invalidos ou faltar espaco.
 */
int build_subdl_search_url(
    const char *api_key,
    const char *search_text,
    int use_film_name,
    unsigned int language_code,
    char *url_output,
    size_t url_size);

/**
 * @brief Constroi a URL HTTPS de download no SubDL (`https://dl.subdl.com<subtitle_url>`).
 *
 * @details
 * Valida estritamente que `subtitle_url` comeca com `'/'`, nao contem `..`
 * e possui apenas caracteres seguros de caminho URL (`[A-Za-z0-9._/-]`).
 *
 * @param[in]  subtitle_url Caminho relativo retornado no campo `url` do SubDL.
 * @param[out] url_output   Buffer de destino para a URL HTTPS completa.
 * @param[in]  url_size     Capacidade de `url_output` em bytes.
 * @return `1` se `subtitle_url` for seguro e a URL couber; `0` caso contrario.
 */
int build_subdl_download_url(
    const char *subtitle_url,
    char *url_output,
    size_t url_size);

/**
 * @brief Interpreta o JSON retornado por `GET https://api.subdl.com/api/v1/subtitles`.
 *
 * @details
 * Extrai ate `max_entries` objetos do array `"subtitles"`, armazenando o
 * caminho relativo seguro `url` em `entry.id`, `release_name` (ou `name`) em
 * `entry.name` e a data (`YYYY-MM-DD`, se presente) em `entry.date`.
 *
 * @param[in]  json_response Corpo JSON da resposta HTTP.
 * @param[out] entries       Opcional; vetor que recebe as legendas extraidas.
 * @param[in]  max_entries   Capacidade maxima de `entries`.
 * @param[out] out_count     Opcional; quantidade de legendas validas extraidas.
 * @return `PARSE_OK`, `PARSE_NOT_FOUND`, `PARSE_EMPTY` ou `PARSE_UNRECOGNIZED`.
 */
ParseStatus parse_subdl_search_response(
    const char *json_response,
    SubtitleEntry *entries,
    size_t max_entries,
    size_t *out_count);

#endif

/** @} */
