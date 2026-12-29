# ZeroFG para Steam Deck · Validação de 0.6.0-deck.2

**O que foi medido** · Tempo que a camada acrescenta antes de pedir a apresentação de um quadro real e tempo até a resposta do driver. A cena sintética manteve perto de 60 envios por segundo a partir de 30 quadros reais na bancada com folga de GPU.

**O que falta medir** · Atraso físico entre botão e tela, estabilidade em jogos comerciais, qualidade em cenas complexas, consumo e temperatura no Steam Deck LCD e OLED. Nenhum teste utilizou um Deck físico ou o compositor do Modo Jogo. Esta versão é experimental.

## A 30 FPS reais

A interpolação espera o quadro atual, produz uma imagem entre ele e o anterior e a envia primeiro. A opção **Resposta rápida a 30 FPS** inverte a prioridade. A camada pede a apresentação do quadro atual e só depois envia à GPU o trabalho para estimar a imagem seguinte. O semáforo de apresentação ainda precisa ser sinalizado. A GPU pode estar terminando o quadro quando o pedido chega ao driver.

### Resultado na Radeon RX 7800 XT

| Resposta rápida | FPS reais | FPS enviados | Envio p95 | Retorno do driver p95 |
|---|---:|---:|---:|---:|
| Desligada, interpolação | 30,00 | 60,00 | 20,11 ms | 20,29 ms |
| Ligada, real primeiro | 30,00 | 59,99 | 0,21 ms | 0,39 ms |

A tabela compara **sete dos oito pares a 30 FPS**. Nas duas rodadas de cada par, a taxa de entrada da janela analisada precisava estar entre 28,5 e 31,5 FPS e a saída entre 58 e 62 FPS. A mediana das diferenças pareadas no envio p95 foi de **19,90 ms** (de 19,65 a 20,74 ms). Essa é uma medida do tempo de envio na bancada. Não equivale à redução do atraso entre controle e tela.

Nas oito rodadas com previsão, a saída na janela analisada variou de 59,98 a 60,01 FPS. O envio p95 ficou entre 0,17 e 0,24 ms. O maior intervalo entre dois envios foi de 19,13 ms. Uma troca ao vivo entre previsão, interpolação e previsão voltou a estabilizar em 30 → 60 a cada etapa, sem recriar a cadeia de imagens.

### Ocorrências e repetições

- **Rodada 12, interpolação a 30 FPS.** O intervalo máximo entre envios chegou a 917,95 ms. A entrada medida caiu para 21,15 FPS e a saída para 41,96 FPS. Não foi possível determinar a causa da pausa. O par inteiro, incluindo a rodada 11 com previsão, ficou fora da tabela. Na repetição do par, ambas as saídas voltaram a cerca de 60 FPS.
- **Rodada 18, 40 FPS.** O driver retornou `VK_ERROR_OUT_OF_DATE_KHR` durante o aquecimento. A aplicação recriou a cadeia de imagens. O verificador interrompeu a série após a rodada. A inspeção do registro confirmou que os 256 envios da metade analisada tiveram sucesso. O resultado foi calculado a partir desse registro. O par repetido não teve outra recriação.
- O [CSV](validacao/radeon-rapida-1280x800.csv) preserva as 28 rodadas iniciais na ordem em que aconteceram e as quatro repetições em separado. As repetições não substituem os resultados iniciais.

### Conferência da meta dinâmica

| Entrada solicitada | FPS reais | FPS enviados | Modo final | Quadros previstos |
|---|---:|---:|---|---:|
| 40 FPS | 40,00 | 60,00 | Interpolação | 0 |
| 45 FPS | 45,00 | 60,00 | Interpolação | 0 |
| 50 FPS | 50,00 | 60,00 | Interpolação | 0 |

São medianas de quatro rodadas por taxa. Comparei duas rodadas com a opção ligada e duas com ela desligada. A camada preservou a entrada e completou os intervalos por interpolação, inclusive quando a opção de resposta rápida estava ligada.

### Método

- O **envio** mede da entrada do quadro real em `vkQueuePresentKHR` na camada até a chamada correspondente ao driver. O **retorno** usa a mesma origem e inclui o tempo dentro do driver. Nenhum dos dois inclui o intervalo até a próxima leitura do controle ou até a luz do painel.
- Cada par usou a mesma taxa e deslocamento inicial do relógio. A ordem foi alternada entre desligada primeiro e ligada primeiro. Foram oito pares a 30 FPS e dois em cada uma das outras taxas. Cada rodada solicitou nove segundos de quadros. A análise usa a segunda metade dos envios registrados, excluindo o aquecimento. O p95 de cada rodada usa a posição `ceil(0,95 × N)` entre os tempos ordenados. Cada coluna de tempo nas tabelas usa a mediana dos p95 das rodadas incluídas.
- O CSV inclui as taxas calculadas pelos horários dos quadros reais e dos envios, o pior intervalo entre envios, a janela observada, os quadros previstos e um indicador de recriação da cadeia de imagens. `predict` identifica a opção configurada, `mode` o último modo informado. `phase_ns` é o deslocamento solicitado na partida da cena em relação à grade de 60 Hz do teste.
- A Radeon RX 7800 XT com driver 26.12.1 executou os shaders em 1280×800. Uma adaptação temporária usou janela Win32 oculta e chamadas equivalentes de sistema e relógio no Windows. O teste registrou os tempos sem salvar imagens e sem simular a confirmação de exibição. Não houve medição de varredura do painel. O ZIP distribuído contém somente binários Linux x86-64.

## Imagem e cadência

- Nos testes visuais separados em 1280×800, foram 48 pares de imagens por cenário, nos modos automático e compatível, com movimento contínuo ou mudança de direção. Para um deslocamento de 8 pixels por quadro real, a mediana nas duas bordas foi de 4 pixels no sentido do movimento. O teste verificou também parada, corte e uma marca fixa de dois pixels. A leitura foi restrita a uma faixa horizontal de 96 linhas em memória, porque salvar cada quadro completo em disco interferia na cadência. Em jogos reais ainda pode haver distorções, sobretudo nas mudanças bruscas de câmera e áreas recém-reveladas.
- No [modelo reproduzível](layer/tests/units.cpp), `CompareRealFirst` usa 16 fases, 60 quadros de aquecimento e 600 quadros contabilizados por fase. Assume 4 ms de trabalho total, 0,3 ms para a cópia e uma margem de 3 ms para o compositor. Os dois modos preenchem 60 posições por segundo. O p95 de envio calculado passa de 20,7 para 0,3 ms e o de apresentação em uma fila FIFO idealizada passa de 40,1 para 19,3 ms. **Esses valores são de simulação.**
- O teste Vulkan confere a ordem dos envios, as dependências da GPU, a troca de perfil com o jogo aberto, uma tela simulada de 90 Hz, as mudanças de taxa, redimensionamento e perda da cadeia de imagens em ambos os lados do par. Também cobre sRGB e 10 bits em SDR.

## Linux e integração

A máquina virtual Debian 13 x86-64 usou Xvfb, Mesa 25.0.7 e lavapipe (Vulkan por software). Os testes desta seção usaram a biblioteca distribuída em tempo real, sem escala de relógio.

- A instalação foi exercitada com uma conta sem privilégios, em uma pasta com espaços e acentos. A API Python do Decky foi simulada. Foram verificados os 21 arquivos do plugin, os 9 do teste portátil, a instalação com permissões de execução perdidas na extração, a persistência do perfil por jogo, a troca da previsão, a reinstalação e a remoção. O inicializador remanescente continuou repassando o comando original.
- A cena de 480×270 iniciada pelo plugin passou a enviar 60 quadros por segundo a partir de 30 reais após o aquecimento. O teste portátil a 1280×800 manteve 60 → 60 em modo nativo nas quatro janelas avaliadas. Com apenas três threads de renderização por software em 480×270, o controlador pausou a geração e o teste comparativo marcou o resultado como inconclusivo.
- Uma aplicação Direct3D 11 sintética de 480×270 com Wine 10 e DXVK 2.6 recebeu a opção de fila curta. Durante as 11 janelas após as duas de aquecimento, a taxa foi de 30 → 60 FPS. A mediana dos p95 por janela foi de 1,24 ms até o envio e 1,49 ms até o retorno. Com a opção desligada, uma das dez janelas após o aquecimento entrou em proteção. Esses testes verificam que a opção chega ao DXVK e não isolam seu impacto na latência.
- Outra aplicação sintética de 480×270, em Direct3D 12 com Wine 10 e [VKD3D-Proton 3.2](https://github.com/HansKristian-Work/vkd3d-proton/releases/tag/v3.2), usou o mesmo inicializador e a fila curta desligada. Completou duas rodadas. Na primeira, com 360 quadros, houve uma pausa inicial por sobrecarga e as últimas nove janelas registraram 30 → 60. Na segunda, com 480 quadros, as 14 janelas após o aquecimento ficaram em 30 → 60. As medianas dos p95 foram de 1,58 ms até o envio e 1,84 ms até o retorno. O monitor virtual não forneceu informações de cor nem confirmação de apresentação por quadro.

### Limites do renderizador por software

Com nove threads em 480×270, o teste portátil fez as quatro rodadas de nove segundos. As duas rodadas com previsão sustentaram 30 → 60 nas 12 janelas analisadas. A interpolação convencional entrou em proteção e permaneceu em 30 → 30 nas 13 janelas. Por isso o relatório retornou **comparação inconclusiva**, sem calcular ganho de latência. O teste de troca em tempo real (opção `--toggle-prediction` de `tests/e2e.py`) também não conseguiu sustentar a etapa de interpolação nessa máquina. A troca passou no relógio de teste e na Radeon em tempo real.

A detecção de sobrecarga depende da velocidade do renderizador. Com a CPU restrita a quatro processadores virtuais e quatro threads de lavapipe, o teste com `--overload` confirmou a pausa na meta de 60 e o retorno da interpolação ao informar 40 Hz (30 → 39,7 FPS). A cena em tempo real também passou por desligamento, limite manual e sobreposição. Esses casos validam o comportamento nessas condições específicas.

## Verificações de desenvolvimento

- [Os 51 cenários](validacao/vulkan.csv) passaram com validação de sincronização Khronos 1.4.370 e também na verificação de cadência sem a camada de validação. Foram 22 casos específicos do Deck, incluindo 11 de previsão. Cada bateria passou em 50 de 51 na primeira execução. Sob carga concorrente, `deck-switch` terminou em modo de proteção na primeira bateria e `deck-resize` na segunda. Ambos passaram ao repetir isoladamente com os mesmos limites. O servidor X de 24 bits não oferecia o formato dos três testes de 10 bits por canal. Esses casos foram executados em um servidor com profundidade de 30 bits.
- Nessas duas baterias, cada segundo simulado durou três segundos reais (`--time-scale 3`). Com isso, a CPU teve tempo para renderizar e gravar imagens de verificação. As taxas simuladas não entram nos resultados de desempenho da Radeon nem nos testes Linux em tempo real.
- O jogo de teste passou a reportar os erros de validação sem filtrar as mensagens de sincronização. Na versão 1.4.363, oito casos registraram `WRITE_AFTER_PRESENT`. Há uma [correção posterior no validador da Khronos](https://github.com/KhronosGroup/Vulkan-ValidationLayers/pull/13248) para o rastreamento de acessos na apresentação. Os alertas não reapareceram com 1.4.370. Essa diferença, sozinha, não prova a origem de todos os alertas. Como controle, o validador novo detectou duas escritas conflitantes em um programa separado, sem enviar o comando inválido à GPU.
- Passaram os testes C++, os 43 testes Python no Linux e os 14 testes do painel em Node. A verificação de tipos e a compilação do painel também passaram. A interface foi exercitada em português e inglês, com largura de 280 e 340 pixels e dados simulados.
- Uma compilação Linux a partir de uma cópia limpa gerou os mesmos binários. O empacotamento em Python 3.13 no Linux e 3.12 no Windows gerou ZIPs idênticos. Outras versões do compressor podem mudar o SHA-256 de um ZIP recompilado mesmo quando os arquivos internos coincidem.

- O shader passou pelo `spirv-val` para Vulkan 1.1. Com o compilador do RADV do Mesa 25.0.7 em modo `VANGOGH` sem hardware, a criação dos pipelines funcionou nos formatos RGBA8, BGRA8, A2B10G10R10 e A2R10G10B10. Foram 15 pipelines no modo automático e 14 no compatível, incluindo a previsão. A sondagem omitiu a alocação de memória física. Ela verifica a compilação e não mede execução na APU.
- Os dois ZIPs contêm a mesma `libVkLayer_ZEROFG.so` de produção. SHA-256 da biblioteca `604d5884e67453ce72db46b5ca76d2bc7663cb4b7ef131052e678c8cff60600a`. O [arquivo de somas da versão](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.2/SHA256SUMS.txt) se refere aos ZIPs completos.

## Como conferir no seu Deck

1. Siga o [guia de instalação](README.md#como-instalar-no-steam-deck) ou rode o [teste portátil](bench/LEIA-ME.md) no modo Desktop, a 60 Hz, com `python3 medir.py --comparar-30`. O teste executa quatro rodadas alternadas. O relatório marca a comparação como inconclusiva se a taxa ou o modo não se sustentarem.
2. Compare no mesmo jogo a geração desligada, a interpolação e a resposta rápida. Mantenha a mesma cena, taxa real, resolução e limite de energia. Use o indicador **Real primeiro** para confirmar se a previsão entrou.
3. Para medir o atraso entre comando e imagem, filme juntos o botão e a tela em alta velocidade. Repita ao menos 30 vezes por configuração e compare a mediana e o p95. Veja [como interpretar os tempos](README.md#leitura-das-métricas).

A [validação de 0.5.0-deck.1](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/15f9a00bc8e510ce15d5b433f0bb2f73e8ffdc7d/VALIDACAO.md) compara o perfil dinâmico anterior com o multiplicador manual 2×. Os números dessa versão não foram usados no comparativo atual.
