# ZeroFG para Steam Deck · v0.6.0-deck.8

[Instalar ou atualizar pelo Decky](README.md#como-atualizar-pelo-decky) · [Validação anterior](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.7/VALIDACAO.md)

A .8 manteve a meta dinâmica de 60 FPS. A diferença de tempo foi pequena e dependeu da carga. A 30 FPS fixos, o modelo de apresentação deu o mesmo resultado nas duas versões. **Não houve medição do botão até a tela em um Steam Deck.** Os testes não permitem concluir se o Trails fica abaixo de 80 ms.

## Mudanças no Real primeiro

- Se a fila estiver vazia e o trabalhador já tiver confirmado a conclusão da GPU, o jogo pode reutilizar aquele recurso sem outra consulta ao driver. A decisão aproveita a verificação da fila feita no planejamento do quadro. Cópias diretas e previsões canceladas continuam exigindo verificação.
- Em ritmo quase estável a 60 Hz, uma oscilação curta em torno da média pode ajustar a estimativa do próximo intervalo em até 0,75 ms. A decisão altera a inserção de uma previsão. O quadro real mantém o envio imediato.
- Com confirmações de apresentação regulares, duas amostras rápidas podem reduzir a margem inicial de 4,5 ms até o mínimo de 2,5 ms. Quando a fila exige mais margem, a correção tem prioridade sobre as amostras rápidas.

## Simulação a 60 Hz

[Programa do teste](bench/replay.cpp) · [240 linhas de resultados](validacao/replay-60-v8.csv)

Cada versão recebeu 2,88 milhões de quadros reais após o aquecimento, em 120 cenários. As colunas de tempo vão da entrada do quadro real na camada até a tela simulada. A tabela mostra médias simples dos resultados dos cenários, incluindo a média dos p95 de cada cenário. A última coluna soma as atualizações de tela sem uma nova imagem.

| Entradas e confirmações | Cenários | FPS enviados .7 → .8 | Média em ms .7 → .8 | p95 em ms .7 → .8 | Atualizações vazias .7 → .8 |
|---|---:|---:|---:|---:|---:|
| Variáveis com confirmação | 18 | 59,937 → 59,937 | 14,321 → 14,245 | 22,075 → 22,020 | 670 → 671 |
| Variáveis sem confirmação | 18 | 59,881 → 59,886 | 19,598 → 19,622 | 30,960 → 30,941 | 1.225 → 1.161 |
| Fixas com confirmação | 42 | 60,001 → 60,000 | 13,513 → 13,456 | 21,097 → 21,017 | 10 → 8 |
| Fixas sem confirmação | 42 | 60,000 → 59,996 | 18,700 → 18,373 | 29,657 → 29,168 | 63 → 9 |
| Todos | 120 | 59,973 → 59,972 | 16,362 → 16,220 | 25,719 → 25,509 | 1.968 → 1.849 |

A raiz do erro quadrático médio dos intervalos de envio em relação a 16,67 ms caiu de 4,171 para 4,159 ms na média dos cenários. Houve 119 atualizações vazias a menos no total, uma diferença pequena diante do número de imagens enviadas. Não houve espera programada para o quadro real em nenhuma das versões.

O p95 diminuiu em 44 casos, ficou igual em 62 e aumentou em 14. A maior regressão foi de 28,651 para 29,027 ms nas mudanças em patamares sem confirmação, com oscilação de 1,6 ms e margem de composição de 1 ms. Na rampa de 30 a 59 FPS com confirmação, oscilação de 1,6 ms e composição de 3 ms, o p95 subiu de 21,512 para 21,567 ms e as atualizações vazias passaram de 18 para 22. Nos 12 cenários a 30 FPS fixos, a média dos p95 foi de 20,109 ms nas duas versões.

### Método

Cada combinação simula 16 fases iniciais do painel e 1.800 entradas por fase, descartando as primeiras 300. São 24.000 quadros reais por linha. O modelo usa fila FIFO, envio do real após 0,3 ms, trabalho sintético de 2 a 7 ms e atraso de confirmação de até 0,2 ms. Compara três prazos de composição (1, 3 e 6 ms), dois níveis de oscilação (0 e 1.600 µs) e confirmação ligada ou desligada. A mesma sequência pseudoaleatória é aplicada a ambas as versões.

Na coluna `input`, os valores positivos são FPS constantes. O valor `0` indica a sequência repetida de 30 a 59 e de volta a 30, mudando a cada quadro. O valor `-1` combina duas ondas senoidais. O valor `-2` alterna patamares de 85 quadros a 30, 42, 55, 36, 47, 59, 40 e 33 FPS. Os dois últimos perfis usam oscilação pseudoaleatória. Nenhum é uma captura do Trails.

`late_pct` mede a parcela de quadros reais que perderam a primeira atualização elegível por causa da fila. `held` conta esperas planejadas para enviar o real, zero em todas as linhas. O simulador não reproduz bloqueios no driver, saturação de GPU ou o tempo que a camada leva para devolver o controle ao jogo.

Em um checkout da .8 com a tag da .7 disponível, compile a mesma carga contra cada cabeçalho.

```sh
work=$(mktemp -d)
git show v0.6.0-deck.7:layer/src/deck_pacer.h > "$work/deck_pacer.h"
c++ -std=c++20 -O2 -I"$work" bench/replay.cpp -o "$work/replay7"
c++ -std=c++20 -O2 -Ilayer/src bench/replay.cpp -o "$work/replay8"
"$work/replay7" > "$work/v7.csv"
"$work/replay8" > "$work/v8.csv"
printf '%s\n' "$work"
```

O CSV consolidado acrescenta a coluna `version`. O simulador usa 60 Hz por padrão. Uma segunda execução dos dois binários de teste reproduziu as mesmas 120 linhas de cada versão. A sequência de números pseudoaleatórios pode variar entre bibliotecas padrão de C++.

### Teste com variação do tempo de composição

[Resultados da segunda bateria](validacao/stress-60-v8.csv)

Para repetir a segunda bateria, execute cada binário com `--stress`. São outros 120 cenários por versão, com novas sementes, patamares de 49 quadros, oscilações aleatórias de até 0,9 ou 2,35 ms, geração de 3 a 9 ms e atraso de confirmação de até 0,9 ms. A cada 300 entradas, o prazo de composição alterna entre o valor inicial da coluna `latch_ms` e o complemento para 7 ms. Por exemplo, 1 ms alterna com 6 ms.

Nas duas versões a média de envio foi 59,868 FPS. A média até a tela simulada passou de 18,474 para 18,437 ms e a média dos p95 aumentou de 28,522 para 28,545 ms. O total de atualizações vazias caiu de 9.433 para 9.349. Não houve espera planejada para o real. Os resultados mistos reforçam que o ganho depende do cenário.

## Vulkan na GPU do computador

[Dados das oito rodadas](validacao/radeon-60-v8.csv)

A cena em 1280 × 800 usou a Radeon RX 7800 XT com uma adaptação temporária para Windows e janela oculta. A GPU executou as cópias e a geração de quadros. A instrumentação registrou entrada, apresentação e fim do controle de ritmo. Cada grupo usou a ordem .7, .8, .8, .7, com 720 quadros reais por rodada e análise dos 540 centrais. As oito rodadas passaram nas verificações de ordem e prazos, sem erros de apresentação.

| Carga com oscilação | FPS enviados .7 → .8 | p95 da camada em ms .7 → .8 | p95 até a tela simulada em ms .7 → .8 |
|---|---:|---:|---:|
| 30 a 59 FPS, com tela simulada a 60 Hz | 59,951 → 59,947 | 0,271 → 0,278 | 21,642 → 21,380 |
| 30 FPS, sem confirmação de tela | 59,780 → 59,971 | 0,368 → 0,347 | Indisponível |

São médias de duas rodadas por versão e carga. Houve variação entre as rodadas e parte do teste coincidiu com a compilação de outros testes. A diferença é pequena demais para estimar um ganho no hardware do Deck. O p95 da camada mede a duração da chamada no processador, que pode terminar antes do trabalho assíncrono da GPU.

## Linux e atualização pelo Decky

- O build Linux x86-64 com Zig 0.16.0 e glibc 2.31 reproduziu a biblioteca e a cena publicadas na .7. Na .8, os manifestos de produção, depuração e testes coincidiram nos 22 arquivos de origem. Os dois ZIPs foram gerados novamente e conferidos por SHA-256.
- Passaram a verificação de tipos, 17 testes do painel, 55 testes Python no Linux, incluindo os de empacotamento, e as unidades C++ em Linux e Windows. Há testes específicos para perda de confirmações, margem mínima, confirmação duplicada, fila e consulta repetida de conclusão da GPU.
- A busca automática e a manual foram exercitadas com o JavaScript extraído da .7 publicada e uma ponte Decky simulada. Com um jogo aberto, o instalador não foi acionado. Com o jogo fechado, o pedido de confirmação incluiu a versão, a URL e o SHA-256 do plugin. A .8 não ofereceu reinstalar a si mesma.
- Em um ambiente Linux isolado com a API do Decky simulada, a troca do pacote da .7 pelo da .8 atualizou a biblioteca Vulkan e preservou as configurações e os perfis de teste. O teste não inclui a janela de confirmação de um Deck físico.

### Apresentação Vulkan em Linux

Os [11 cenários de integração](validacao/linux-60-v8.csv) passaram em 12 execuções no Debian 13.8 com Mesa lavapipe e validador Khronos 1.4.370. O teste de 40 FPS é uma variação de bancada do caso de 44 FPS. A tela de 60 Hz foi simulada com três segundos de relógio real por segundo de teste. As colunas de FPS e tempo do CSV registram a última janela de cada execução.

Nas passagens aprovadas, os 1.920 pares verificados respeitaram a ordem do quadro real e o cálculo do prazo de previsão. A cena variável apresentou cobertura de 99,862% das atualizações da tela no intervalo avaliado. Não houve alertas do validador. O teste de recurso ocupado (`deck-60-slot`) falhou no critério de cadência na primeira tentativa, com 68,07% de envios diretos na metade final. Ao repetir na mesma escala de tempo, o percentual foi 100% e a recuperação após o bloqueio simulado passou. Não isolamos a causa da diferença.

O [teste portátil](validacao/portatil-60-v8.csv) rodou por 36 segundos a 480×270 com `--variar`, sem dilatação de tempo. Depois de duas janelas de aquecimento, as 33 restantes tiveram medianas de 39,2 FPS reais e 60 FPS enviados, com saída entre 59,0 e 60,8 FPS. A mediana dos p95 na camada foi de 0,393 ms. Não houve pausas ou descartes após o aquecimento. A tela virtual não forneceu confirmações de exibição.

## Upscale automático

As medições de desempenho acima são da camada Vulkan **sem upscale**. O filtro é opcional e aplicado pelo compositor depois da geração. O executável de teste e a biblioteca de produção permaneceram idênticos após adicionar o controle ao painel e ao serviço em Python.

- Os testes automatizados cobrem as duas convenções de filtro do Gamescope, perfis, resoluções, monitores externos, frequência, perda de foco, sobrecarga, escolhas manuais, restauração e falhas de comunicação.
- Com o ZIP final instalado no Debian, um servidor Xvfb e o `xprop` real, o teste criou as propriedades de uma tela interna de 60 Hz, verificou a seleção do FSR e a restauração do filtro linear. Também verificou a volta à resolução nativa, HDR e mudança manual do filtro. As propriedades de retorno do Gamescope foram simuladas. O Xvfb não processou imagens com FSR.
- O painel foi exercitado com uma ponte Decky simulada em português. A inspeção de texto e disposição usou uma prévia local em duas larguras. Faltam a confirmação no painel real, a avaliação visual da nitidez e a medição do custo de GPU no Deck.

Para isolar o filtro, repita a mesma cena a 1152×720, primeiro com escala linear e depois com **Upscale automático** e confirmação de FSR ativo. Mantenha o limite, a resolução e os gráficos iguais. Observe se os FPS reais caem ou se surgem pausas. O tempo de geração do ZeroFG não inclui todo o custo do compositor.

## Como conferir no Steam Deck

1. Siga o [passo a passo de instalação](README.md#como-instalar-no-steam-deck). Use tela de 60 Hz, limitador do Steam desligado e FPS do jogo livres. Ative **Gerar quadros**, **60 FPS dinâmicos** e **Real primeiro**.
2. No Trails, repita o mesmo percurso entre duas áreas com cargas diferentes. Compare .7 e .8 com os mesmos ajustes e inverta a ordem na segunda rodada. Em **Avançado → Exportar diagnóstico**, confira `layer_p95_ms`, `busy_slots`, `phase_locked` e `display_p95_ms`. Ausência de confirmações não significa atraso zero.
3. Para o teste sintético opcional, extraia o [ZIP de teste](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.8/DeckFG-Teste-v0.6.0-deck.8.zip) e rode `python3 medir.py --variar`. Veja [como ler os resultados](bench/LEIA-ME.md).
4. Para estimar o tempo completo, filme botão e tela juntos a 240 quadros por segundo ou mais. Repita a mesma ação em diferentes faixas de FPS e conte os quadros do vídeo do acionamento até a primeira resposta visual. A 240 quadros/s, cada quadro do vídeo representa cerca de 4,17 ms. A identificação do acionamento é aproximada.
