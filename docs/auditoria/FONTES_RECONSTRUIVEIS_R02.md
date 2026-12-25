# Fontes ARM reconstruídos de bases Git e patch

Continuação: [compilação a partir do pacote de fontes](BUILD_FONTES_RECONSTRUIDOS_R02.md)
integra posteriormente esta restauração ao build limpo de 722 unidades e
ao corpus de 147 processos. Os resultados abaixo conservam o escopo da
primeira campanha, limitada à restauração e configuração.

Este avanço continua a [receita v8](METADADOS_GERADOS_R02.md).
O novo provedor reconstrói a árvore completa de configuração usando três
arquivos Git exportados de commits explícitos e um patch binário portátil.
A restauração não copia arquivos da árvore de referência nem consulta os
repositórios originais. O pacote continua privado: este registro publica
inventários, hashes, relatórios e ferramentas próprias, sem os corpos de
fontes, patches, SDK ou binários de terceiros.

## Procedência e identidade

| Componente | Commit |
|---|---|
| QEMU | `dcf4e8ddc0900bb2e37ad8a808cef04214f6020a` |
| DTC | `b6910bec11614980a21e46fbccc35934b671bd81` |
| keycodemapdb | `f5772a62ec52591ff6870b7e8ef32482371f22c6` |

Há 233 caminhos diferentes entre as bases exportadas e a árvore aceita,
registrados em patch de 1.269.422 bytes. Essa contagem representa arquivos
alterados, acrescentados ou retirados; não representa bibliotecas
reescritas nem decisões de licença. Conteúdo adicional dos fornecedores
sem repositório próprio também entra no patch, com identidade final
conferida pelo inventário.

O inventário restaurado contém exatamente os 11.214 arquivos da referência
v8. A política preserva bytes e representa os sete links do arquivo Git
principal como arquivos normais contendo seus destinos, conforme o
checkout Windows certificado com `core.symlinks=false`. Não há conversão
de LF para CRLF. Diretórios `.git`, caches Python e objetos do build não
são usados como fontes da restauração.

Descriptor do pacote, SHA-256:
`01e371ca18b282949a58fe310f8e55f8cea864c5174f99520a5ca3cd3e6189b3`.
Patch, SHA-256:
`7b6d342367c21b0c1d1e98122f62c10b4748bfd717d2b64ab42a7d7285148f4f`.

## Execução e verificações

`native_source_provider.py capture` recebe repositório, referência, pacote
v8 e destino novo. A referência é usada para preparar as diferenças e
conferida antes e depois. `restore` recebe somente o pacote de fontes e um
destino novo, confere os hashes dos payloads antes de criar o destino,
extrai as bases, confere seu inventário, aplica o patch e confere o
inventário final. Os caminhos precisam permanecer dentro do destino.

O Git 2.43 instalado recusou a opção global `--no-lazy-fetch` na primeira
tentativa, antes de exportar fontes. A execução aceita usa a variável
`GIT_NO_LAZY_FETCH=1` e bloqueia todos os transportes por configuração Git,
incluindo HTTPS. Uma consulta HTTPS foi recusada pelo bloqueio de
transporte. A captura e a restauração aceitas não fizeram downloads.

A árvore restaurada alimentou uma configuração nova com a ferramenta
vinculada à receita v8, SDK e Python explícitos, Meson 1.5.0 instalado de
wheel local e limite de dois jobs. Passaram:

- inventário completo de 11.214 arquivos e 1.515 templates selecionados,
  sem sobreposições;
- seis headers gerados iguais aos templates após os tokens de caminhos;
- 2.090 descritores de compilação completos com a assinatura aceita
  `8000d657451d7daa6c25889f356dbc9319ce3e030230a2d91319b098482c704f`;
- 287 descritores de geração extraídos do Ninja novo iguais ao plano v8;
- conferência de que os fontes originais e materializados não mudaram.

`probe_native_source_provider.py` aprovou dez controles com fixtures
pequenas próprias: restauração válida; descriptor, archive e patch
alterados; inventário final errado; destino existente preservado; Python
com `-O`; tentativa de escape; hardlink recusado; link simbólico
materializado como arquivo normal. São controles da ferramenta, distintos
da restauração real dos 11.214 arquivos e da configuração descritas acima.

## Evidências e limites

[Manifesto](execucao/r02-fontes-reconstruiveis/manifesto.json) e
[arquivo textual](execucao/r02-fontes-reconstruiveis/evidencia-texto.zip)
contêm 22 entradas. SHA-256 do ZIP:
`e63d4238eddd37a34093827935f66fe8cd955efbaf099659606058083ad9005c`.
`collect_native_source_evidence.py` usa uma lista explícita de relatórios
e ferramentas próprias; os payloads privados e logs de configuração não
integram o arquivo publicado. Não inclui telemetria do computador.

O ganho demonstrado é a reconstrução exata dos fontes de configuração a
partir de bases e diferenças explícitas, dispensando a árvore antiga na
restauração. Há custo de armazenamento das bases/patch e de preparação e
verificação. Não houve nova compilação das 722 unidades, novo corpus de
147 processos, promoção de DLL ou medição de runtime nesta etapa; essas
validações anteriores permanecem vinculadas ao marco v8.

Ainda falta provisionar e disponibilizar legalmente todos os fontes e
SDK necessários em checkout limpo/CI, revisar notices/licenças e integrar
o pacote de fontes ao fluxo de distribuição. Os hashes publicados não
disponibilizam os payloads privados. O provedor de compilação ainda usa
seus templates v8: esta etapa demonstra o fornecimento da árvore completa
de configuração, sem substituir silenciosamente a receita de compilação.
Variantes, sete plataformas, fidelidade física, lifecycle, soak/RSS,
desempenho IRQ e velocidade global 1,00x–3,00x/Livre continuam nos gates
da auditoria. A meta integral permanece ativa.
