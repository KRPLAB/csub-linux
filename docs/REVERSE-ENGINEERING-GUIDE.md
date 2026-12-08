# Guia Educacional de Análise Estática no Linux

Este guia documenta a metodologia de **análise estática segura** aplicada durante o estudo de binários Windows legados no Linux — sem nunca executar os arquivos analisados nem instalar certificados externos no sistema. Todos os nomes de arquivos e domínios abaixo são ilustrativos.

## Princípio fundamental: nunca executar binários desconhecidos

Ao estudar um aplicativo legado Windows em um ambiente Linux, a regra básica de segurança é tratar todos os artefatos como **somente leitura**:
- Nunca abrir ou executar `.exe`, `.dll` ou `.sys` via Wine ou em máquina de uso diário.
- Nunca importar certificados `.cer` / `.crt` de terceiros no repositório de confiança do sistema ou do navegador.

## Ferramentas utilizadas no Linux

- `file`, `sha256sum`: identificação de arquitetura (PE32 vs PE32+) e registro de integridade.
- `pe_inspect` (`tools/pe_inspect.c`): utilitário didático em C11 incluído neste repositório para listar cabeçalhos PE/COFF, seções e entradas de importação sem executar o binário.
- `strings -n 5` e `strings -e l -n 5`: extração de literais ASCII e UTF-16LE (padrão Win32/Delphi/C++).
- `objdump -d -M intel`: desmontagem x86 e x86-64.
- `openssl x509`: inspeção de certificados DER/PEM.
- `python3`: busca de referências cruzadas (XREFs) e leitura de tabelas de salto (*jump tables*).

---

## Passo 1 — Triagem inicial e fronteira de componentes

O primeiro passo antes de abrir um disassembler é mapear quais arquivos participam da funcionalidade principal e quais são componentes auxiliares:

```sh
./build/pe_inspect ./amostra/MenuExtension.dll
./build/pe_inspect ./amostra/SubtitleClient.exe
./build/pe_inspect ./amostra/AuxService.exe
```

Separar o escopo logo no início evita desperdiçar horas em módulos acessórios (instaladores, serviços em segundo plano ou drivers) e evidencia imediatamente quando um instalador embute componentes sem relação com a funcionalidade anunciada.

---

## Passo 2 — Cuidado com falsos positivos em `strings`

Olhar apenas a saída de `strings` leva facilmente a conclusões erradas quando bibliotecas grandes (como OpenSSL, zlib ou frameworks HTTP) são linkadas estaticamente no executável:

| Hipótese inicial por `strings` | Causa do falso positivo | Como confirmar com desmontagem |
| --- | --- | --- |
| *"O hash do vídeo é MD5"* | Símbolos `EVP_md5` do OpenSSL linkado estaticamente | Localizar a função que abre o arquivo de vídeo (`ifstream`/`CreateFile`) e conferir o loop de leitura (ex.: somatório 64-bit dos primeiros e últimos 64 KiB) |
| *"Existe um campo `client_version`"* | RTTI/metadados internos de structs de bibliotecas TLS | Rastrear as XREFs reais da string de URL ou do builder de requisição HTTP |
| *"A requisição é `GET`"* | URLs exibidas em logs ou ajuda | Inspecionar a função HTTP chamada logo após montar os parâmetros (ex.: `POST` com `application/x-www-form-urlencoded`) |

**Lição prática:** strings formulam hipóteses; somente **XREFs + instruções desmontadas** provam o comportamento real.

---

## Passo 3 — Convertendo offsets de arquivo em endereços virtuais (VMA)

Para encontrar o código que referencia uma string encontrada no arquivo binário:

1. Inspecione a tabela de seções (`objdump -h` ou `pe_inspect`).
2. Calcule o deslocamento entre o *File offset* e o *Virtual Memory Address (VMA)* da seção `.rdata` ou `.data`:
   $$\text{VMA} = \text{file\_offset} + (\text{section\_VMA} - \text{section\_file\_offset})$$
3. Procure o endereço resultante (em *little-endian* no x86 32-bit, ou via deslocamento RIP-relative `lea reg, [rip + disp32]` no x86-64) na desmontagem de `.text`.

---

## Passo 4 — Lendo *Jump Tables* e fluxos de decisão

Extensões de menu de contexto costumam despachar itens em um `switch` compilado como *jump table*:

```asm
cmp  ecx, 5
ja   default_case
lea  rdx, [rip + ...]        ; base da imagem
mov  eax, DWORD PTR [rdx + rcx*4 + table_rva]
add  rax, rdx
jmp  rax
```

Lendo os `uint32` da tabela com `struct.unpack_from("<I", ...)` em Python, é possível mapear exatamente cada opção de interface ao respectivo argumento ou rotina executada — sem adivinhação.

---

## Passo 5 — Auditoria de certificados X.509 (`openssl x509`)

Sempre que um pacote ou instalador contiver um arquivo `.cer`, `.crt` ou `.pem`, inspecione-o estaticamente antes de qualquer coisa:

```sh
openssl x509 -inform DER -in RootCA.cer -noout -text
```

Sinais de alerta clássico de interceptação TLS local (MITM):
1. **`Subject == Issuer`** com **`CA:TRUE`** (autoridade certificadora raiz autoassinada).
2. **Validade excessivamente longa** (ex.: 40 a 60 anos).
3. **Ausência de `CRL Distribution Points` ou `OCSP`** (sem mecanismo de revogação remota).
4. **Ferramentas auxiliares no mesmo pacote** que:
   - registram drivers de filtro de rede em kernel;
   - importam a CA no repositório `Root` do sistema operacional ou configuram `security.enterprise_roots.enabled` / banco NSS do Firefox;
   - injetam tags `<script>` ou modificam cabeçalhos HTTP/HTTPS em trânsito a partir de um domínio remoto.

**Por que isso é crítico do ponto de vista de segurança:** instalar uma CA raiz controlada por terceiros no sistema operacional enfraquece a cadeia de confiança global do TLS. Qualquer comprometimento da chave privada ou do domínio remoto que fornece os scripts injetados passa a afetar a navegação HTTPS do usuário.

---

## Passo 6 — Reconstrução limpa (*clean-room*) sobre APIs abertas

Em vez de depender de protocolos proprietários ou software legado de código fechado, o `csub-linux` foi desenhado como um cliente Linux independente em C11:
- Utiliza o algoritmo público de **hash OpenSubtitles 64-bit**.
- Consome exclusivamente **APIs HTTPS públicas** (**OpenSubtitles REST API v1** e **SubDL REST API v1**) com validação TLS padrão do sistema operacional.
- Implementa extração ZIP segura em C (`zlib` + verificação de CRC-32 + proteção anti-*Zip Slip* + gravação atômica `O_CREAT|O_EXCL`).
