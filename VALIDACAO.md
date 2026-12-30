# ZeroFG para Steam Deck · Validação da versão 0.6.0-deck.3

**O ZeroFG precisa se adaptar ao jogo quando o FPS varia.** O teste principal passou por 37 → 44 → 52 → 34 → 30 → 47 → 60 → 39 → 30 → 41 FPS, com rampas e pequenas variações entre os quadros. O alvo de saída continuou em 60 FPS. Nenhuma configuração fixa a entrada em 44 FPS.

**Limite dos resultados.** Os testes usaram cenas sintéticas. Faltam medições no Steam Deck LCD ou OLED com o Gamescope, no remake de *Trails in the Sky 2nd Chapter* e com um controle e uma tela físicos. Os números de envio não comprovam atraso inferior a 80 ms entre botão e imagem. [Como instalar e configurar o plugin](README.md#como-instalar-no-steam-deck).

## A pausa por sobrecarga

Na comparação abaixo, a cena sintética produziu 44 FPS. A notificação de conclusão da GPU só podia chegar a partir de 19 ms do envio. O relógio do teste foi estendido em três vezes. A simulação manteve o custo real da geração separado do atraso de notificação. As taxas vêm da janela final da cena.

| Versão | FPS reais | FPS enviados | Estado | Geração p95 | Conclusão p95 |
|---|---:|---:|---|---:|---:|
| deck.2 | 44,0 | 44,0 | Pausa | Sem medição separada | Sem medição separada |
| deck.3 | 44,0 | 60,0 | Interpolação, grade original | 7,98 ms | 19,38 ms |

A versão anterior podia atribuir à geração o tempo que a camada passou aguardando o próprio jogo ou a fila. A atual usa os contadores de tempo da GPU quando disponíveis. A proteção continua atuando se a fila crescer, o driver bloquear, a GPU ficar sobrecarregada ou não houver imagem extra.

Em outro ensaio, a tela simulada recebeu três picos de **22 ms** e depois trabalho contínuo de **18 ms** por interpolação. A confirmação só podia chegar após 19 ms. O plugin pausou uma vez no começo, reduziu a grade de movimento e voltou a gerar. A resolução de saída continuou em 480×270. Os últimos dois terços de cada trecho produziram os resultados abaixo. O primeiro terço e o fim da transição ficaram fora dessas médias.

| FPS reais de referência | 37 | 34 | 39 | 36 | 41 |
|---|---:|---:|---:|---:|---:|
| Envios por segundo | 58,7 | 59,0 | 60,1 | 59,7 | 59,8 |

O teste `deck-varying-cost` verifica a presença da pausa inicial e rejeita uma segunda pausa nessa sequência. O mesmo ensaio passou com e sem a validação de sincronização. A simplificação troca precisão na estimativa de movimento por custo menor na GPU. Se a carga continuar excessiva, o ZeroFG pode voltar a pausar.

## Variação a cada quadro

O [teste lógico `TestContinuousRate`](layer/tests/units.cpp) muda a taxa de entrada a cada quadro, sem patamares fixos. Uma onda entre 30,5 e 59,5 FPS recebe uma variação de até 0,5 FPS para cada lado. O custo simulado da geração varia de 2 a 7 ms, com mais 1 ms até a confirmação. A fila pode ter um envio anterior pendente. O cenário simula folga de processamento e contabiliza o que a lógica decide gerar, sem usar uma GPU ou compositor.

| Tela informada | Quadros reais | Extras planejados | Dos quais previstos | Extras pulados | Pausas por sobrecarga | Saída média planejada |
|---|---:|---:|---:|---:|---:|---:|
| 60 Hz | 12.000 | 4.712 | 1.471 | 7 | 0 | 59,77 FPS |
| 90 Hz | 12.000 | 4.713 | 1.479 | 9 | 0 | 59,78 FPS |

O perfil volta ao modo nativo quando a taxa se aproxima da meta. Pular um quadro extra preserva a apresentação do real sem suspender a geração nos quadros seguintes.

## DirectX no Linux com o ZIP de produção

Uma conta comum executou o inicializador instalado com o plugin. O ambiente usou Debian 13, Wine 10.0, DXVK 2.6 e VKD3D-Proton 3.2.0, com Mesa lavapipe 25.0.7 em uma máquina virtual. A janela tinha 480×270, em Xorg virtual de 60 Hz. O computador processou os gráficos na CPU. O relógio funcionou em tempo real.

A cena DirectX 11 em sRGB passou por todas as taxas da sequência inicial em **um único processo**. A transição entre duas taxas ocupou metade de cada trecho. Testamos a fila padrão e a opção de fila curta. Em **cada rodada** a primeira janela acusou sobrecarga e a segunda iniciou a recuperação com movimento simplificado. Nas 33 janelas seguintes houve 26 de interpolação, 6 de previsão e 1 em modo nativo, sem novas pausas. A taxa de entrada observada foi de 30,0 a 59,9 FPS.

| Cena | Fila curta | Mediana de envios por segundo | Faixa de envios | Pausas após o aquecimento |
|---|---|---:|---:|---:|
| DX11 variável | Desligada | 60,0 | 57,5 a 60,9 | 0 de 33 |
| DX11 variável | Ligada | 60,0 | 57,5 a 61,0 | 0 de 33 |
| DX11 a 44 FPS | Desligada | 60,0 | 59,7 a 60,0 | 0 de 15 |
| DX11 a 44 FPS | Ligada | 60,0 | 55,0 a 60,6 | 0 de 15 |
| DX11 a 30 FPS | Ligada | 60,0 | 30,0 a 60,0 | 1 de 9 |
| DX12 a 30 FPS | Ligada | 60,0 | 60,0 a 60,0 | 0 de 9 |

[Dados das seis execuções](validacao/dxvk-v3.csv). Cada linha representa cerca de um segundo. A tabela exclui as duas primeiras janelas de cada rodada. As amostras curtas podem passar de 60 durante uma transição. Os valores medem envios ao driver. O compositor pode exibir menos quadros.

Na rodada DX11 fixa de 30 FPS, a proteção reduziu a grade durante a cena e a geração voltou a 60. A fila curta continua opcional. O ganho depende do jogo e das configurações do Proton.

## Resposta dos quadros reais a 30 FPS

**Envio** mede o tempo entre a entrada do quadro real na camada e a chamada de apresentação ao driver. **Retorno** inclui a duração da chamada. A previsão usa um semáforo para que o driver aguarde a GPU antes de exibir a imagem. O tempo de envio pode ser curto enquanto a renderização ainda está ocorrendo.

### Comparação das versões na Radeon RX 7800 XT

| Resposta rápida ligada | FPS reais | Envios por segundo | Envio p95 | Retorno p95 |
|---|---:|---:|---:|---:|
| deck.2 | 30,00 | 60,00 | 0,224 ms | 0,391 ms |
| deck.3 | 30,00 | 60,00 | 0,079 ms | 0,205 ms |

O ganho em ritmo constante é pequeno. A diferença maior aparece na retomada após travadas. Em três rodadas por versão, inserimos quatro travadas de cerca de 63 ms por rodada. Nas 12 ocorrências estáveis de cada versão, a deck.2 retomou a previsão oito quadros depois. A deck.3 retomou no primeiro par estável seguinte. Nenhuma delas previu movimento usando o intervalo longo. A mediana do envio do quadro seguinte caiu de 18,97 para 0,09 ms. [Dados das travadas](validacao/travadas-v3-1280x800.csv).

### Resposta rápida desligada e ligada na mesma versão

| deck.3 | FPS reais | Envios por segundo | Envio p95 | Retorno p95 |
|---|---:|---:|---:|---:|
| Interpolação | 30,00 | 59,99 | 19,03 ms | 19,19 ms |
| Real primeiro | 30,00 | 60,00 | 0,093 ms | 0,209 ms |

A diferença de cerca de 19 ms é entre os modos da mesma versão. A resposta rápida já existia na deck.2. O jogo continua lendo o controle no próprio ritmo.

### Quando um quadro extra chegaria tarde

O teste `deck-predict-block` bloqueia duas apresentações e simula duas tentativas sem imagem livre. Em cada uma das três rodadas isoladas houve quatro cancelamentos, dois por prazo vencido e dois por falta de imagem. Os registros confirmaram que nenhuma previsão cancelada chegou ao driver e nenhum quadro real foi apresentado duas vezes.

### Método e limites da bancada física

- A Radeon usou o driver Windows 26.12.1, a lógica da camada e os shaders do projeto com uma adaptação de testes para a janela e o relógio do Windows. A resolução foi 1280×800 e a janela ficou oculta. O ZIP contém apenas o binário Linux x86-64.
- [Resultados de 32 rodadas](validacao/radeon-v3-1280x800.csv). Cada rodada durou cerca de nove segundos. A análise usou a segunda metade dos envios, com 4.702 quadros reais e 3.669 gerados. A ordem das configurações foi alternada. As rodadas 1 a 16 formam oito pares de versões e as rodadas 17 a 24 formam quatro pares de modos. As tabelas mostram medianas das taxas e dos p95 de cada rodada. As últimas oito rodadas exercitaram 40, 44, 45 e 50 FPS.
- Os critérios para comparar rodadas foram entrada a até 1,5 FPS da taxa solicitada, saída a até 2 FPS de 60 e nenhuma apresentação rejeitada na janela analisada. As 32 rodadas passaram.
- Na [execução variável em 1280×800](validacao/variacao-v3-1280x800.csv), houve 35 janelas sem pausa e mediana de 60 envios por segundo. Em um ensaio separado com superfície sRGB, as duas versões receberam `VK_ERROR_OUT_OF_DATE_KHR` do driver do Windows na mudança para uma cena mais rápida. A aplicação recriou a superfície e completou a sequência. Sem o plugin esse evento não ocorreu. As duas execuções variáveis do DXVK no Linux terminaram sem essa recriação.
- Em oito verificações de movimento a 1280×800, as grades normal e reduzida passaram nos modos automático e compatível. Um objeto que avançou oito pixels teve avanço previsto mediano de quatro. Verificamos também inversão, parada, corte de cena e um traço fixo de dois pixels. A verificação usa os dois quadros reais de cada previsão, inclusive após uma pausa.

## Pacote e compatibilidade

- Passaram os 46 testes Python no Linux, os 14 testes do painel e a verificação TypeScript. A compilação do painel com Rollup e os testes lógicos em C++ também passaram.
- A [bateria Vulkan](validacao/vulkan-v3.csv) tem 61 cenários de renderização e um teste com duas janelas. A primeira série usou o relógio de teste em escala 3 e a camada Khronos 1.4.370 com validação de sincronização nos 61 cenários. A segunda mediu a cadência em escala 2, sem a camada de validação. O teste de duas janelas roda sem a camada Khronos nas duas séries. Os três cenários de 10 bits usaram um servidor X virtual de 30 bits porque o de 24 bits não oferecia o formato.
- Dos 62 casos de cada série, 61 passaram de primeira no formato suportado. Os dois resultados fora do esperado ocorreram no mesmo intervalo, com as duas séries disputando o renderizador por CPU. Em `deck-predict-block`, o p95 da geração chegou a 26,18 ms e o último relatório ainda indicava pausa. Em `overlay`, o modo manual chegou a 43 envios por segundo para 30,3 FPS reais. Os dois casos passaram em **três repetições isoladas cada**, mantendo os limites originais. A geração no primeiro ficou em 5,7 a 5,9 ms no p95. O segundo ficou em 59 a 60 envios por segundo. Não houve erro reportado de validação Vulkan.
- A instalação em uma conta Linux sem privilégios usou uma interface Decky simulada e os arquivos dos ZIPs. Foram verificados os perfis por jogo, a persistência, a reinstalação, a desinstalação e a execução do jogo sem injeção após a remoção. O carregamento pelo Vulkan Loader e as trocas de modo durante a execução usaram a biblioteca de produção.
- Os oito casos que verificam as imagens previstas foram repetidos com captura dos dois quadros de entrada de cada previsão. Passaram com e sem a camada Khronos. Na série de cadência, todos terminaram com 30 → 60 FPS.
- O [teste portátil](bench/LEIA-ME.md) com `--variar` teve mediana de 59,8 envios por segundo e nenhuma pausa nas 33 janelas posteriores ao aquecimento. As duas comparações `--comparar-30` no renderizador por CPU foram **inconclusivas**. Das [48 janelas após o aquecimento](validacao/portatil-v3.csv), 21 de 24 por modo atingiram o intervalo de 58 a 62 envios por segundo no modo solicitado. Houve duas janelas de pausa na interpolação e uma na previsão. As oito rodadas terminaram em 30 → 60. O teste exige que todas as janelas atendam aos critérios para calcular um ganho de latência de envio.
- A troca entre previsão, interpolação e previsão passou no mesmo processo. O teste de sobrecarga não provocou o aviso com oito threads do lavapipe. Limitado a cinco CPUs virtuais e cinco threads, ele confirmou a pausa a 60 Hz e a retomada em 30 → 39,7 ao informar 40 Hz. Essa troca testa a proteção e não é uma recomendação para o jogo.
- O `spirv-val` validou para Vulkan 1.1 os 14.180 bytes do shader de previsão presentes na biblioteca. O compilador RADV do Mesa em modo `VANGOGH` sem hardware criou 232 pipelines em 16 combinações de duas grades, dois modos e quatro formatos (RGBA8, BGRA8, A2B10G10R10 e A2R10G10B10). A sonda simulou memória, imagens, buffers e conjuntos de descritores. O compilador criou os pipelines, mas a sonda não executou os shaders na APU. A grade em 1280×800 foi de 320×200 para 160×100.
- Os dois ZIPs passaram na verificação de integridade e contêm a mesma biblioteca de produção. SHA-256 da biblioteca `9b6291bb92311d54e6a926eb75106ba9ad8abfef809f080825bf6579ee2e8e6c`. As [somas dos arquivos publicados](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.3/SHA256SUMS.txt) cobrem os dois ZIPs completos.

## Como conferir a latência real

Filme o botão e a tela juntos em alta velocidade. Registre o primeiro efeito visível após cada acionamento. Converta a contagem de quadros em milissegundos multiplicando por 1.000 e dividindo pelos FPS da câmera. Repita pelo menos 30 vezes por ajuste, no mesmo trecho e com a mesma taxa de quadros reais. Compare a mediana e o p95 com a geração desligada, a interpolação e a resposta rápida. [Interpretação das métricas](README.md#leitura-das-métricas).

[Validação da versão anterior](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.2/VALIDACAO.md)
