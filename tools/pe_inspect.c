/**
 * @file pe_inspect.c
 * @brief Utilitario educacional somente leitura para inspecao de cabecalhos PE/COFF (Windows).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * @details
 * Le metadados basicos (formato PE32/PE32+, arquitetura, timestamp COFF,
 * entry point RVA, tamanho da imagem e nomes das secoes) sem carregar nem
 * executar o binario analisado.
 *
 * @defgroup csub_tools Utilitarios de Analise Estatica
 * @{
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/**
 * @brief Verifica sem overflow se o intervalo `[offset, offset + length)` cabe em `file_size`.
 *
 * @param[in] file_size Tamanho total do buffer do arquivo.
 * @param[in] offset    Deslocamento inicial em bytes.
 * @param[in] length    Tamanho do trecho necessario.
 * @return `1` se o intervalo for valido; `0` caso contrario.
 */
static int has_range(size_t file_size, size_t offset, size_t length)
{
    return offset <= file_size && length <= file_size - offset;
}

/**
 * @brief Le um inteiro sem sinal de 16 bits little-endian no buffer do arquivo.
 *
 * @param[in] data   Buffer do arquivo PE.
 * @param[in] offset Deslocamento em bytes.
 * @return Valor `uint16_t` lido.
 */
static uint16_t read_u16(const unsigned char *data, size_t offset)
{
    return (uint16_t)data[offset] | ((uint16_t)data[offset + 1] << 8);
}

/**
 * @brief Le um inteiro sem sinal de 32 bits little-endian no buffer do arquivo.
 *
 * @param[in] data   Buffer do arquivo PE.
 * @param[in] offset Deslocamento em bytes.
 * @return Valor `uint32_t` lido.
 */
static uint32_t read_u32(const unsigned char *data, size_t offset)
{
    return (uint32_t)data[offset]
        | ((uint32_t)data[offset + 1] << 8)
        | ((uint32_t)data[offset + 2] << 16)
        | ((uint32_t)data[offset + 3] << 24);
}

/**
 * @brief Traduz o campo `Machine` do cabecalho COFF para um nome legivel de arquitetura.
 *
 * @param[in] machine Codigo de maquina COFF (ex.: `0x014c`, `0x8664`).
 * @return Nome textual da arquitetura.
 */
static const char *machine_name(uint16_t machine)
{
    switch (machine) {
    case 0x014c:
        return "Intel 386";
    case 0x8664:
        return "AMD64";
    case 0x01c0:
        return "ARM";
    case 0xaa64:
        return "ARM64";
    default:
        return "desconhecida";
    }
}

/**
 * @brief Valida a estrutura DOS/PE/COFF e imprime metadados e secoes do binario.
 *
 * @param[in] data      Buffer contendo o arquivo completo em memoria.
 * @param[in] file_size Tamanho total do buffer em bytes.
 * @return `0` se for um PE valido; `1` em caso de formato invalido ou truncado.
 */
static int inspect_pe(const unsigned char *data, size_t file_size)
{
    if (!has_range(file_size, 0, 0x40) || data[0] != 'M' || data[1] != 'Z') {
        fprintf(stderr, "Arquivo sem cabecalho DOS/PE valido.\n");
        return 1;
    }

    const uint32_t pe_offset = read_u32(data, 0x3c);
    if (!has_range(file_size, pe_offset, 24)
        || data[pe_offset] != 'P'
        || data[pe_offset + 1] != 'E'
        || data[pe_offset + 2] != 0
        || data[pe_offset + 3] != 0) {
        fprintf(stderr, "Assinatura ou cabecalho PE truncado/invalido.\n");
        return 1;
    }

    const uint16_t machine = read_u16(data, pe_offset + 4);
    const uint16_t section_count = read_u16(data, pe_offset + 6);
    const uint32_t timestamp = read_u32(data, pe_offset + 8);
    const uint16_t optional_size = read_u16(data, pe_offset + 20);
    const size_t optional_offset = (size_t)pe_offset + 24;

    if (!has_range(file_size, optional_offset, optional_size)
        || optional_size < 60) {
        fprintf(stderr, "Cabecalho opcional PE ausente ou truncado.\n");
        return 1;
    }

    const uint16_t magic = read_u16(data, optional_offset);
    if (magic != 0x010b && magic != 0x020b) {
        fprintf(stderr, "Formato de cabecalho opcional PE nao reconhecido.\n");
        return 1;
    }

    const size_t section_offset = optional_offset + optional_size;
    if (section_count > (file_size - section_offset) / 40) {
        fprintf(stderr, "Tabela de secoes PE truncada.\n");
        return 1;
    }

    printf("Formato: PE%s\n", magic == 0x010b ? "32" : "32+");
    printf("Maquina: %s (0x%04X)\n", machine_name(machine), machine);
    printf("Secoes: %u\n", section_count);
    printf("Timestamp COFF: %u\n", timestamp);
    printf("Entry point RVA: 0x%08X\n", read_u32(data, optional_offset + 16));
    printf("Tamanho da imagem: 0x%08X\n", read_u32(data, optional_offset + 56));

    printf("Nomes das secoes:\n");
    for (uint16_t i = 0; i < section_count; ++i) {
        const size_t name_offset = section_offset + (size_t)i * 40;
        printf("  %.*s\n", 8, (const char *)(data + name_offset));
    }

    return 0;
}

/**
 * @brief Ponto de entrada do utilitario `pe_inspect`.
 *
 * @param[in] argc Quantidade de argumentos (esperado `2`).
 * @param[in] argv Vetor de argumentos (`argv[1]` = caminho do arquivo PE).
 * @retval 0 Inspecao concluida com sucesso.
 * @retval 1 Erro de leitura ou arquivo PE invalido.
 * @retval 2 Uso incorreto da linha de comando.
 */
int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "Uso: %s <arquivo.exe>\n", argv[0]);
        return 2;
    }

    FILE *file = fopen(argv[1], "rb");
    if (file == NULL) {
        perror("Nao foi possivel abrir o arquivo");
        return 1;
    }

    if (fseek(file, 0, SEEK_END) != 0) {
        perror("Nao foi possivel ler o tamanho do arquivo");
        fclose(file);
        return 1;
    }

    const long file_length = ftell(file);
    if (file_length < 0 || fseek(file, 0, SEEK_SET) != 0) {
        perror("Nao foi possivel determinar o tamanho do arquivo");
        fclose(file);
        return 1;
    }

    const size_t file_size = (size_t)file_length;
    unsigned char *data = malloc(file_size == 0 ? 1 : file_size);
    if (data == NULL) {
        fprintf(stderr, "Memoria insuficiente para ler o arquivo.\n");
        fclose(file);
        return 1;
    }

    const size_t bytes_read = fread(data, 1, file_size, file);
    const int read_error = ferror(file);
    if (fclose(file) != 0 || read_error || bytes_read != file_size) {
        fprintf(stderr, "Falha ao ler o arquivo completo.\n");
        free(data);
        return 1;
    }

    const int result = inspect_pe(data, file_size);
    free(data);
    return result;
}

/** @} */
