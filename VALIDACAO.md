# ZeroFG para Steam Deck · v0.6.0-deck.7

## Atualizações pelo painel

A .7 muda o painel e a verificação de pacotes. Usa os binários de produção da .6 sem alterações. A biblioteca Vulkan e a cena de teste foram extraídas dos ZIPs publicados após a comparação dos hashes. As medições de cadência abaixo comparam a .5 à .6 e continuam como referência. A .7 não reivindica redução adicional de latência.

- A verificação de tipos, os 17 testes do painel e os 14 testes de empacotamento passaram. A cobertura inclui versões numéricas como `.9` e `.10`, pré-lançamentos, arquivos de origem diferente, hash inválido, cache adulterado, intervalo diário, recuperação após falha e início de jogo durante a consulta.
- Um teste do painel compilado usou a lista pública do GitHub com as cinco versões até a .6. Com a versão instalada simulada como .5, o painel selecionou o ZIP da .6 com o SHA-256 correto. Com a .7, o painel não ofereceu uma versão antiga. Uma versão futura fictícia exercitou o aviso, o botão de atualização e o bloqueio durante um jogo. A ponte simulada recebeu apenas o pedido de instalação após o clique, sem confirmação automática.
- Os textos e estados foram verificados em português e inglês. A prévia local usou os textos em português em duas escalas com componentes simulados. A confirmação e a instalação da próxima versão no Decky de um Steam Deck físico ainda precisam de validação.

Para repetir os testes locais, use `npm run check`, `npm test` e `python3 -m unittest discover tests -p test_package.py`. Para conferir no Deck, siga o [passo a passo de atualização](README.md#como-atualizar-pelo-decky). Se a .7 for a versão mais recente, **Verificar agora** deve informar que ela já está instalada.

## Resultados da .6 a 60 Hz

A .6 mantém **Real primeiro** entre 30 e 59 FPS, com meta dinâmica de 60 FPS. No cenário simulado com FPS variando quadro a quadro e confirmações de tela, o p95 da chegada do quadro real à camada até a apresentação caiu de **22,65 para 21,51 ms**. Houve **18 atualizações sem imagem nova**, contra 97 na .5. A 30 FPS fixos, o p95 permaneceu igual.

**Ainda falta medir do botão à tela no Steam Deck com Trails in the Sky 2nd Chapter.** O teste começa na chamada `vkQueuePresentKHR`. A leitura do controle, a simulação do jogo, o trabalho antes da chamada, a varredura da tela e a resposta dos pixels ficam fora da medição. Não há garantia de ficar abaixo de 80 ms.

## O que mudou

- **Previsão do próximo intervalo.** A 60 Hz, o agendador estima a tendência dos oito últimos intervalos válidos por regressão linear. Ignora pequenas oscilações e limita a correção da tendência a 4 ms. Uma mudança entre intervalos superior a 4 ms interrompe o cálculo da tendência. Com confirmações estáveis, o agendador considera os intervalos após a mudança. Sem elas, usa a estimativa curta e conservadora.
- **Fila de apresentação.** Com a referência de 60 Hz estável e taxa fracionária, três atrasos nas seis últimas confirmações já permitem descartar uma previsão para aliviar a fila. Isso cobre o caso de 40 FPS em que só os quadros alternados se atrasavam.
- **Retorno ao jogo.** Durante a geração com Real primeiro a 60 Hz, o limitador interno deixa de esperar depois do envio do quadro real. O limitador continua operando no modo nativo.
- **Recurso ocupado.** No caminho direto, quando a cópia anterior ainda está usando o recurso da GPU, o plugin envia o quadro original com os semáforos do jogo. Preserva a área em uso e recomeça o histórico sem interpolar sobre o quadro omitido. Nesse caso a sobreposição do ZeroFG pode desaparecer por um quadro.

## Comparação reproduzível a 60 Hz

[Simulador em C++](bench/replay.cpp) · [240 linhas de resultados](validacao/replay-60-v6.csv) · [Relatório da .5](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.5/VALIDACAO.md)

Cada par segue a ordem **.5 → .6**. O p95 indica o tempo máximo observado para os 95% mais rápidos dos quadros reais no trecho simulado. A tabela usa antecedência de 3 ms exigida pelo compositor e oscilação de chegada de até 1,6 ms, exceto a última linha, que reproduz o cenário problemático da .5.

| Entrada | Confirmações | Envios/s | Média em ms | p95 em ms | Atualizações sem imagem nova |
|---|---|---|---|---|---|
| 30–59, rampa | Sim | 59,83 → 59,97 | 14,67 → 13,74 | 22,65 → 21,51 | 97 → 18 |
| 30–59, rampa | Não | 59,67 → 59,84 | 19,34 → 19,07 | 30,98 → 30,59 | 197 → 90 |
| 30 | Sim | 60,00 → 60,00 | 12,76 → 12,76 | 20,23 → 20,23 | 0 → 0 |
| 40 | Sim | 60,00 → 60,01 | 13,55 → 13,03 | 21,18 → 20,92 | 0 → 0 |
| 44 | Sim | 60,01 → 60,01 | 13,56 → 13,11 | 21,20 → 20,80 | 0 → 0 |
| 59 | Sim | 60,00 → 60,01 | 13,59 → 13,10 | 21,12 → 20,63 | 0 → 0 |
| 40, antecedência de 6 ms e sem oscilação | Sim | 60,00 → 60,00 | 15,65 → 14,60 | 30,75 → 22,42 | 0 → 0 |

### Limites e regressões

- Nas 120 combinações, o p95 de apresentação caiu em 62, permaneceu igual em 51 e aumentou em 7, com precisão de 0,001 ms. A maior piora foi **0,56 ms** a 59 FPS fixos, com confirmações, antecedência de 6 ms e oscilação de 1,6 ms.
- O ritmo de envio e as atualizações da tela são medidas diferentes. Na primeira linha, o p95 entre envios continuou em 26,03 ms. A raiz do erro quadrático médio dos intervalos em relação a 16,67 ms subiu de 4,841 para 4,871 ms. A redução das atualizações vazias não garante a ausência de artefatos ou engasgos.
- Nos testes adicionais com oscilação de 1,6 ms e antecedência de 3 ms, a curva suave com confirmações passou de 39 para 19 atualizações vazias e a troca brusca de patamares passou de 82 para 72. Na troca brusca **sem** confirmações, houve uma piora de 64 para 81, mesmo com p95 de apresentação menor, de 31,21 para 31,05 ms.

### Método

Cada combinação simula 16 fases iniciais do painel e 1.800 entradas por fase, descartando as primeiras 300. São 24.000 quadros reais por linha. O modelo usa fila FIFO, envio do real após 0,3 ms, trabalho sintético de 2 a 7 ms e atraso de confirmação de até 0,2 ms. Compara três prazos de composição (1, 3 e 6 ms), dois níveis de oscilação (0 e 1.600 µs) e confirmação ligada ou desligada. A mesma sequência pseudoaleatória é aplicada a ambas as versões.

Na coluna `input`, os valores positivos são FPS constantes. O valor `0` indica a sequência repetida de 30 a 59 e de volta a 30, mudando a cada quadro. O valor `-1` combina duas ondas senoidais. O valor `-2` alterna patamares de 85 quadros a 30, 42, 55, 36, 47, 59, 40 e 33 FPS. Os dois últimos perfis usam oscilação pseudoaleatória. Nenhum é uma captura do Trails.

`late_pct` mede a parcela de quadros reais que perderam a primeira atualização elegível por causa da fila. `held` conta esperas planejadas para enviar o real, zero em todas as linhas. O simulador não reproduz bloqueios no driver, saturação de GPU ou o tempo que a camada leva para devolver o controle ao jogo.

Em um checkout da .6 com a tag da .5 disponível, compile a mesma carga contra cada cabeçalho.

```sh
work=$(mktemp -d)
git show v0.6.0-deck.5:layer/src/deck_pacer.h > "$work/deck_pacer.h"
c++ -std=c++20 -O2 -I"$work" bench/replay.cpp -o "$work/replay5"
c++ -std=c++20 -O2 -Ilayer/src bench/replay.cpp -o "$work/replay6"
"$work/replay5" > "$work/v5.csv"
"$work/replay6" > "$work/v6.csv"
printf '%s\n' "$work"
```

O CSV consolidado acrescenta a coluna `version`. O simulador usa 60 Hz por padrão. Os dois arquivos de resultados foram reproduzidos byte a byte.

## Cena Vulkan na GPU do computador

A cena em 1280 × 800 rodou numa Radeon RX 7800 XT em uma adaptação temporária do teste para Windows. A GPU executou as cópias e a geração de quadros. A janela Win32 ficou oculta. A instrumentação registrou os instantes da entrada na camada, da apresentação e do fim do controle de ritmo. Houve 12 rodadas com 720 quadros reais cada, na ordem .5, .6, .6, .5 por grupo. Foram analisados os 540 centrais de cada rodada. Todas passaram pelo verificador de ordem e prazos de sua versão, sem erros de apresentação.

[Dados das 12 rodadas](validacao/radeon-60-v6.csv)

- **59 FPS com oscilação, sem confirmação de tela.** O p95 do tempo entre a entrada na camada e o fim do controle de ritmo passou de 0,377 para 0,183 ms e de 0,421 para 0,165 ms nos dois pares. É um ganho pequeno no tempo de CPU. A taxa de envio da .6 ficou entre 59,875 e 59,986 FPS.
- **FPS variável, tela simulada a 60 Hz.** Na primeira bateria, a carga da CPU variou e os resultados foram mistos. Em um par a .5 teve 26 atualizações vazias e a .6 teve 4. No outro, a .5 teve zero e a .6 teve 6. Os dois pares foram repetidos após o pico de carga, mantendo os resultados originais no CSV.
- **Repetição com FPS variável.** O p95 até a apresentação simulada passou de 22,355 para 21,919 ms e de 23,169 para 22,350 ms. Os intervalos p95 entre envios aumentaram de 25,845 para 26,036 ms e de 25,927 para 26,384 ms. A taxa de envio da .6 ficou entre 59,869 e 59,946 FPS.

No CSV, `variable_and_fake=1` identifica a rampa repetida e o relógio de exibição simulado. O valor 0 identifica os testes a 59 FPS com o driver local. `batch=2` é a repetição. São poucas rodadas em hardware diferente do Deck. Elas não medem o ganho físico no portátil.

## Linux e empacotamento

- A compilação cruzada com Zig 0.16.0 para Linux x86-64 e glibc 2.31 reproduziu os hashes da biblioteca e da cena da .5. Na .6, os arquivos de produção, depuração e testes vieram da mesma revisão de 22 arquivos de entrada. Os dois ZIPs foram gerados duas vezes, com resultados idênticos.
- Passaram a verificação de tipos, 14 testes do painel, 47 testes Python no Linux e os testes unitários C++. O novo teste de atraso alternado encontrou 600 reais obstruídos em 9.600 na .5. A .6 passou no mesmo teste. A simulação contínua de 60 Hz enviou 59,965 FPS sem pausas ou descartes.
- Em Debian 13.8 com Mesa lavapipe, Xvfb e validação de sincronização Khronos 1.4.370, os dez casos selecionados passaram, dois na segunda tentativa. Sob carga alta de CPU, a primeira tentativa de `deck-44-lcd` excedeu o tempo de espera e `deck-60-slot` falhou no critério de cadência. Ambos passaram quando a carga caiu, na mesma escala de tempo. Nenhuma execução apresentou aviso do validador Vulkan. Veja as [12 execuções](validacao/linux-60-v6.csv), incluindo as falhas. O caso de 40 FPS usou uma variante de bancada do teste de 44 FPS, com 240 quadros.
- O caso `deck-60-slot` simulou um recurso de cópia ocupado e verificou o envio único da imagem original, o reinício do histórico e a retomada das previsões. A coluna `busy_slots` descreve a janela final, depois da injeção. O caso de FPS variável preencheu 99,86% das atualizações após o primeiro terço na tela simulada. Os testes Vulkan selecionados usaram relógio dilatado 3×. Esse recurso existe apenas no binário de depuração.
- O ZIP de produção foi instalado em conta sem privilégios com o Decky simulado. Passaram a verificação de perfis, opções de DXVK, troca de modo, desligamento e remoção. A cena de 30 FPS estabilizou em 30 → 60 após o aquecimento inicial.
- O [teste portátil do ZIP](validacao/portatil-60-v6.csv) rodou por 36 s em 480 × 270, sem dilatação de tempo. Descartadas duas janelas de aquecimento, as 33 restantes apresentaram mediana de 39 FPS reais e 60 enviados, com saída de 58,7 a 60,7 FPS, sem pausas ou descartes. A mediana dos p95 de tempo na camada foi 0,39 ms. O Xvfb não forneceu confirmações de tela. É um teste funcional em baixa resolução.

## Como conferir no Steam Deck

1. Siga o [passo a passo de instalação](README.md#como-instalar-no-steam-deck). Use tela de 60 Hz, limitador do Steam desligado e FPS do jogo livres. Ative **Gerar quadros**, **60 FPS dinâmicos** e **Real primeiro**.
2. No Trails, repita o mesmo percurso entre duas áreas com cargas diferentes. Compare .5 e .6 com os mesmos ajustes e inverta a ordem na segunda rodada. Em **Avançado → Exportar diagnóstico**, confira `layer_p95_ms`, `busy_slots`, `phase_locked` e `display_p95_ms`. Ausência de confirmações não significa atraso zero.
3. Para o teste sintético opcional, extraia o [ZIP de teste](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.7/DeckFG-Teste-v0.6.0-deck.7.zip) e rode `python3 medir.py --variar`. Veja [como ler os resultados](bench/LEIA-ME.md).
4. Para estimar o tempo completo, filme botão e tela juntos a 240 quadros por segundo ou mais. Repita a mesma ação em diferentes faixas de FPS e conte os quadros do vídeo do acionamento até a primeira resposta visual. A 240 quadros/s, cada quadro do vídeo representa cerca de 4,17 ms. A identificação do acionamento é aproximada.
