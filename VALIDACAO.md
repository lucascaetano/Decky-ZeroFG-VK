# ZeroFG para Steam Deck · v0.6.0-deck.9

[Atualizar pelo Decky](README.md#como-atualizar-pelo-decky) · [Resultados da .8](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.8/VALIDACAO.md)

**A .9 respeitou melhor os prazos de aquisição de imagem quando o driver estava ocupado.** A cadência simulada a 30 FPS permaneceu igual à da .8. Os testes de GPU não mostraram uma redução consistente da latência. Sem o Trails rodando em um Deck físico com FSR ativo, a meta de 80 ms do botão até a tela continua sem confirmação.

## Quando o jogo pede uma imagem

Na .8, a consulta do jogo podia aguardar o fim de uma apresentação sintética mesmo com prazo zero. Na .9, se a apresentação ainda ocupa o acesso ao driver, o jogo recebe `VK_NOT_READY` na consulta imediata. Uma espera com prazo finito desconta o tempo já gasto. A conclusão de um trabalho também pode acordar o jogo entre duas consultas periódicas. Uma chamada com espera infinita continua podendo bloquear.

[16 amostras com bloqueio induzido](validacao/acquire-60-v9.csv)

| Prazo pedido | Mediana da chamada na .8 | Mediana da chamada na .9 | Resultado na .9 |
|---|---:|---:|---|
| zero | 8,124 ms | 0,0016 ms | Imagem ainda indisponível |
| 2 ms | 12,261 ms | 2,004 ms | Fim do prazo |

Variação local do teste `deck-30-acquire`, 30 FPS, 1152×720 no Windows. O simulador manteve a apresentação do quadro extra ocupada por mais 8 ms ao receber um sinal do jogo. A duração efetiva varia com o escalonamento do sistema. Foram quatro medições por versão e prazo, alternando a ordem. A coluna `result` registra sucesso (0), indisponível (1) ou fim do prazo (2).

Na .8 a imagem já estava disponível no retorno. Na .9 o jogo recebe o controle antes e pode fazer outro trabalho ou tentar novamente. **A diferença entre as medianas não pode ser subtraída do tempo entre botão e tela.** Se o jogo só usar esperas infinitas, essa diferença pode nem aparecer.

## Real primeiro e GPU

Quando três intervalos reais duram de 30 a 36 ms e os dois últimos diferem em até 2,5 ms, a previsão a 60 Hz pode usar duas etapas de refinamento em vez de quatro no nível mais detalhado. A mudança depende de reaproveitar as imagens do par anterior. Preserva a grade de movimento e o caminho de recuperação sob carga. Há risco de rastros em detalhes finos. A previsão evita limpar uma área temporária exclusiva da interpolação. A gravação também evita duas reinicializações explícitas de comandos Vulkan.

[12 rodadas em Radeon RX 7800 XT](validacao/radeon-60-v9.csv)

| Carga a 1152×720 | FPS enviados .8 → .9 | p95 da camada em ms .8 → .9 | p95 até tela simulada em ms .8 → .9 |
|---|---:|---:|---:|
| 30 FPS estáveis | 60,004 → 59,997 | 0,283 → 0,331 | 15,581 → 15,554 |
| 30 FPS com variação, sem confirmação | 60,002 → 60,001 | 0,280 → 0,308 | Indisponível |
| Quedas para 30 FPS | 59,576 → 59,632 | 0,321 → 0,373 | 19,618 → 20,656 |

Adaptação temporária da cena para Windows com janela oculta, sem FSR. Cada carga usou a ordem .8, .9, .9, .8, com 420 quadros reais por execução e os 300 centrais na análise. A última sequência alternou 45, 30, 30, 52, 30, 30 e 59 FPS com oscilação. A tabela mostra médias das duas execuções por versão, inclusive para os p95. O p95 da camada mede a chamada no processador. A coluna de tela simulada começa na entrada da camada. Todas as rodadas passaram nas verificações de prazos e ordem.

A mediana de tempo de GPU por rodada ficou entre 0,1766 e 0,1782 ms. A coluna `short_requested` conta pedidos de refinamento curto. Os resultados variaram entre execuções, com outros testes em paralelo. Nas quedas, a .9 chegou a enviar mais quadros em uma das rodadas, mas o p95 até a tela simulada subiu cerca de 1 ms na média. A GPU do computador não representa a APU do Deck.

## Simulação a 60 Hz

[Simulador](bench/replay.cpp) · [Resultado padrão](validacao/replay-60-v8.csv) · [Resultado sob variação](validacao/stress-60-v8.csv)

A saída da .9 foi idêntica à da .8 nos 120 cenários padrão e nos 120 com variação adicional. As linhas `deck.8` dos arquivos acima foram conferidas uma a uma e valem também para a .9. Em cada bateria e versão foram 2,88 milhões de quadros reais. A média dos cenários padrão foi de 59,972 FPS enviados e a da segunda bateria foi de 59,868 FPS.

Entre os 12 cenários padrão de 30 FPS, a média ficou em 60,00 FPS enviados, sem espera programada do quadro real. Da entrada na camada até a tela simulada, a média foi 12,47 ms e a média dos p95 foi 20,11 ms. O jogo já tinha processado os comandos e preparado o quadro antes do início desse intervalo. Os custos de GPU são entradas fixadas pelo modelo.

### Método

Cada combinação simula 16 fases iniciais do painel e 1.800 entradas por fase, descartando as primeiras 300. São 24.000 quadros reais por linha. O modelo usa fila FIFO, envio do real após 0,3 ms, trabalho sintético de 2 a 7 ms e atraso de confirmação de até 0,2 ms. Compara três prazos de composição (1, 3 e 6 ms), dois níveis de oscilação (0 e 1.600 µs) e confirmação ligada ou desligada. A mesma sequência pseudoaleatória é aplicada a ambas as versões.

Na coluna `input`, os valores positivos são FPS constantes. O valor `0` indica a sequência repetida de 30 a 59 e de volta a 30, mudando a cada quadro. O valor `-1` combina duas ondas senoidais. O valor `-2` alterna patamares de 85 quadros a 30, 42, 55, 36, 47, 59, 40 e 33 FPS. Os dois últimos perfis usam oscilação pseudoaleatória. Nenhum é uma captura do Trails.

`late_pct` mede a parcela de quadros reais que perderam a primeira atualização elegível por causa da fila. `held` conta esperas planejadas para enviar o real, zero em todas as linhas. O simulador não reproduz bloqueios no driver, saturação de GPU ou o tempo que a camada leva para devolver o controle ao jogo.

Em um checkout da .9 com a tag da .8 disponível, compile a mesma carga contra cada cabeçalho.

```sh
work=$(mktemp -d)
git show v0.6.0-deck.8:layer/src/deck_pacer.h > "$work/deck_pacer.h"
c++ -std=c++20 -O2 -I"$work" bench/replay.cpp -o "$work/replay8"
c++ -std=c++20 -O2 -Ilayer/src bench/replay.cpp -o "$work/replay9"
"$work/replay8" > "$work/v8.csv"
"$work/replay9" > "$work/v9.csv"
printf '%s\n' "$work"
```

O CSV consolidado acrescenta a coluna `version`. O simulador usa 60 Hz por padrão. Compare a saída com a coluna de versão removida das linhas da .8. A sequência de números pseudoaleatórios pode variar entre bibliotecas padrão de C++.

### Teste com variação do tempo de composição

[Resultados da segunda bateria](validacao/stress-60-v8.csv)

Para repetir a segunda bateria, execute cada binário com `--stress`. São outros 120 cenários por versão, com novas sementes, patamares de 49 quadros, oscilações aleatórias de até 0,9 ou 2,35 ms, geração de 3 a 9 ms e atraso de confirmação de até 0,9 ms. A cada 300 entradas, o prazo de composição alterna entre o valor inicial da coluna `latch_ms` e o complemento para 7 ms. Por exemplo, 1 ms alterna com 6 ms.

## Linux e atualização pelo Decky

- Passaram a verificação de tipos, 21 testes do painel, 55 testes Python no Linux e unidades C++. A compilação reproduziu a biblioteca e a cena da .8. Os manifestos de produção, depuração e testes da .9 coincidiram nos 22 arquivos de origem. Os dois ZIPs foram montados duas vezes com SHA-256 idênticos.
- A busca automática e a manual foram exercitadas com o painel extraído do ZIP público da .8 e uma ponte Decky simulada. Com um jogo aberto o instalador ficou bloqueado. Com o jogo fechado, o pedido de confirmação incluiu a versão, a URL e o SHA-256. A .9 não ofereceu reinstalar a si mesma.
- Em Linux isolado com API do Decky simulada, a atualização preservou o arquivo de ajustes e os perfis, inclusive um jogo com upscale ligado e outro com ele desligado. Instalação limpa, reinstalação e desinstalação também passaram.

### Vulkan

Os [16 cenários de integração](validacao/linux-60-v9.csv) passaram em Linux com Mesa lavapipe, Xvfb e o validador Khronos 1.4.370. O teste usou três segundos de relógio real para cada segundo simulado. Entre 2.841 pares verificados, não houve inversões da ordem real → previsão nem divergências de prazo. As colunas de FPS e tempo informam a última janela de cada cenário. O caso `deck-30-acquire` registrou 0,000 e 2,019 ms para as duas consultas no relógio de teste e 30 → 60 FPS. A variação terminou em 40,9 → 59,9 FPS. Com bloqueio deliberado, a saída terminou em 59 FPS e houve um descarte.

O [teste portátil](validacao/portatil-60-v9.csv) rodou por 36 s a 480×270, sem dilatação de tempo, com `--variar`. Após as duas primeiras janelas, as 33 restantes mostraram medianas de 39,2 FPS reais e 60 enviados, com saída entre 59,0 e 60,9 FPS. Houve dois descartes e nenhuma pausa. Não houve confirmação física da tela.

### Upscale automático

O painel compilado foi testado em português e inglês com as funções do Steam simuladas. Foram verificados o pedido de 1152×720, a indicação do tamanho recebido, a restauração da preferência anterior, mudanças manuais e falhas parciais. As prévias em duas larguras usaram componentes simulados. No Linux, o teste usou `xprop` em Xvfb com propriedades simuladas do Gamescope para verificar o pedido de FSR a 1152×720 e a restauração a 1280×800.

O Steam ou o jogo pode recusar o tamanho solicitado. É preciso confirmar **1152×720 · FSR ativo** no aparelho. Os testes não medem o custo do filtro, a nitidez final, a interface real do Decky ou a latência física.

## Como conferir no Steam Deck

1. Siga o [passo a passo de instalação](README.md#como-instalar-no-steam-deck). Use tela de 60 Hz, limitador do Steam desligado e FPS do jogo livres. Ative **Gerar quadros**, **60 FPS dinâmicos** e **Real primeiro**.
2. No Trails, repita o mesmo percurso entre duas áreas com cargas diferentes. Compare .8 e .9 com os mesmos ajustes e inverta a ordem na segunda rodada. Em **Avançado → Exportar diagnóstico**, confira `layer_p95_ms`, `busy_slots`, `phase_locked` e `display_p95_ms`. Ausência de confirmações não significa atraso zero.
3. Para o teste sintético opcional, extraia o [ZIP de teste](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.9/DeckFG-Teste-v0.6.0-deck.9.zip) e rode `python3 medir.py --variar`. Veja [como ler os resultados](bench/LEIA-ME.md).
4. Para estimar o tempo completo, filme botão e tela juntos a 240 quadros por segundo ou mais. Repita a mesma ação em diferentes faixas de FPS e conte os quadros do vídeo do acionamento até a primeira resposta visual. A 240 quadros/s, cada quadro do vídeo representa cerca de 4,17 ms. A identificação do acionamento é aproximada. A 240 quadros/s, 19 intervalos representam cerca de 79 ms e 20 representam 83 ms. Compare a mediana e os piores trechos perto de 30 FPS separadamente.
