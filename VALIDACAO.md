# ZeroFG para Steam Deck · Validação de 0.5.0-deck.1

Na bancada, o perfil dinâmico preservou a entrada de 30 a 50 FPS e enviou perto de 60 FPS na cena sintética com folga de GPU. Quando a interpolação ficou cara demais, a camada voltou a priorizar os quadros reais.

**Não houve medição em um Steam Deck físico.** Os números abaixo não medem o tempo entre acionar o controle e ver a resposta na tela. Também não permitem prever o desempenho de um jogo, o consumo ou a autonomia do aparelho.

## Comparação na Radeon

Usei a mesma camada com dois perfis. O manual 2× preserva o agendador `InlinePacer` do projeto original. O outro perfil usa o novo `DeckPacer`. A tabela mostra a mediana de três execuções por configuração. O p95 mede o tempo dos quadros reais desde a entrada em `vkQueuePresentKHR` até a chamada ao driver.

| Entrada solicitada | Saída manual | Saída dinâmica | Envio p95 manual 2× | Envio p95 dinâmico | Redução do p95 |
|---|---|---|---|---|---|
| 30 FPS | 60,00 FPS | 60,00 FPS | 28,99 ms | 21,05 ms | 27,4% |
| 40 FPS | 60,00 FPS | 60,00 FPS | 32,28 ms | 21,93 ms | 32,1% |
| 45 FPS | 60,00 FPS | 59,98 FPS | 34,76 ms | 23,40 ms | 32,7% |
| 50 FPS | 60,00 FPS | 59,99 FPS | 33,05 ms | 19,37 ms | 41,4% |

[As 24 medições em CSV](validacao/radeon-1280x800.csv) incluem a taxa real, os percentis, o maior intervalo entre envios e o número de recriações de tela. Cada rodada usa a metade final dos eventos para excluir o aquecimento. Calculei o p95 pelo posto `ceil(0,95 × N)` dos tempos em ordem crescente. A redução é `1 − mediana dinâmica / mediana manual`.

- A **Radeon RX 7800 XT** executou os shaders no Windows com o driver 26.12.1. Cada rodada usou uma cena Vulkan de 1280×800 por 9 segundos. Uma adaptação temporária substituiu a janela, o relógio e as chamadas de sistema do Linux pelas equivalentes no Windows. O retorno de apresentação a 60 Hz foi simulado. O teste registrou os horários sem gravar imagens durante a medição.
- A 40 FPS, o p95 dinâmico **variou de 20,49 a 26,26 ms**. A 45 FPS, o maior intervalo entre dois envios chegou a 23 ms. Uma média de 60 FPS ainda pode esconder irregularidades. Houve uma recriação da cadeia de imagens em cada execução manual e nenhuma nas 12 dinâmicas.
- A adaptação inicial do código 0.4.1 sem as correções de recuperação travou ao perder a cadeia de imagens. Por isso, os números comparam os **dois modos na versão corrigida**. Uma primeira série com parâmetro de linha de comando incorreto foi descartada. Em cada rodada incluída confirmei a configuração e o modo efetivamente informado pela camada.

## Modelo de tempo reproduzível

O teste `CompareSubmission` em [units.cpp](layer/tests/units.cpp) usa 16 fases iniciais de sincronização, 60 quadros de aquecimento e 600 amostras por fase, com custos fixos de 4 ms para interpolação e 0,3 ms para cópia. Ambos os agendadores enviaram 60 FPS no modelo.

| Entrada | Manual 2× p95 | Dinâmico p95 |
|---|---|---|
| 30 FPS | 42,2 ms | 20,7 ms |
| 40 FPS | 38,0 ms | 20,7 ms |
| 45 FPS | 36,0 ms | 20,7 ms |
| 50 FPS | 34,9 ms | 20,7 ms |

O modelo isola a escolha de horários. A bateria cobre também 24 a 56 FPS, variação de tempo de quadro, 29,97 FPS, 59,94 Hz, 90 Hz, frequência desconhecida, quedas de desempenho, esgotamento de imagens livres, fila e recuperação. Para repetir, execute `bash scripts/build-layer.sh --test` no Linux.

## Linux e caminho do Steam Deck

- Compilei a biblioteca e os testes em Debian 13 x86-64, Zig 0.16.0, ZeroFG 1.3.0 e Vulkan-Headers 1.4.356. O ELF de lançamento só exporta `vkNegotiateLoaderLayerInterfaceVersion`. O SHA-256 da biblioteca nos dois ZIPs é `a5bf962c2c94060e4de5190faabd4fe041cbeb3496d5d813f9cd2d9e8be2195e`.
- O [compilador RADV](https://docs.mesa3d.org/drivers/radv.html) do Mesa 25.0.7 aceitou os shaders para o alvo virtual `VANGOGH` a 1280×800. Foram 14 pipelines de computação no modo automático e 13 no de compatibilidade, em cada um dos formatos RGBA8, BGRA8, A2B10G10R10 e A2R10G10B10. Esse ensaio offline omitiu alocação de imagens e ligação de recursos numa cópia temporária do motor. O dispositivo virtual não executa os shaders. O pacote usa o motor completo.
- Os **40 cenários Vulkan passaram nas duas baterias** em X11 com lavapipe. Uma ativou a validação de sincronização com Vulkan Loader e camadas Khronos 1.4.363. A outra verificou a cadência com critérios mais rígidos, sem o custo da validação. Onze cenários exercitaram o novo perfil. Usei Xvfb de 24 bits e repeti os dois casos de 10 bits com profundidade de 30 bits. A verificação de movimento exige que a caixa apareça entre os quadros reais e mantenha sua cor. O suporte a 10 bits aqui é SDR.
- Em `--time-scale 3`, cada segundo simulado leva três segundos de relógio real. O jogo de teste, a camada de depuração e a tela simulada compartilham a escala. O plugin e o teste portátil não incluem esse recurso.
- No Wine 10.0 com DXVK 2.6, o aplicativo Direct3D 11 recebeu os dois parâmetros ao ativar a fila curta. Com a opção desligada, nenhum deles foi transmitido. Um `dxvk.conf` de controle com fila de dois quadros preservou o valor 2. A 60 FPS reais o perfil permaneceu nativo. Com entrada de 30 FPS, o renderizador por CPU excedeu o orçamento a 60 Hz e acionou a pausa. A 40 Hz, registrou 30,0 → 39,5 FPS em dez janelas, sem preenchimentos descartados. O primeiro uso com cache frio chegou a bloquear o driver por cerca de cinco segundos nessa máquina virtual.
- Os 39 testes Python passaram no Linux. No Windows, os seis que precisam de recursos do Linux foram pulados. A interface passou na verificação de tipos, nos 14 testes Node e na compilação. Em Chromium, usei componentes simulados do Decky em português e inglês, de 280 a 360 px, com clique, teclado e toque. Falta a validação dos controles físicos e do painel real do Decky.

### Cadência com o driver de CPU

Na passagem sem a camada de validação, calculei os valores abaixo usando a segunda metade dos registros de envio em `presents.csv`, com o relógio de teste em escala 3. As taxas correspondem aos envios ao driver no intervalo, não à leitura de um único segundo do painel.

| Caso do executor | Entrada | Envios por segundo | Envio real p95 |
|---|---|---|---|
| `x2-display` manual | 30,00 | 59,94 | 38,06 ms |
| `deck-lcd` | 30,00 | 60,01 | 22,77 ms |
| `deck-oled` com tela simulada a 90 Hz | 40,00 | 60,00 | 23,51 ms |
| `deck-unknown` em sRGB | 45,00 | 60,02 | 23,76 ms |
| `deck-low-hz` com tela a 40 Hz | 30,00 | 40,00 | 30,70 ms |

A sequência 30 → 40 → 60 → 20 → 45 → 30 FPS passou no mesmo processo, com trabalho simultâneo na fila Vulkan. O teste verifica ausência de interpolação nos trechos estáveis a 60 e 20 FPS e retomada nos demais.

### Instalação e recuperação em tempo real

O perfil de 60 Hz com o ZIP instalado **não sustentou 30 → 60 no lavapipe** na máquina virtual. O teste estrito de 60 FPS detectou a volta ao modo nativo. Em uma medição portátil a 480×270, a saída atingiu 60 FPS por quatro janelas e caiu de novo com o aumento do custo da interpolação. O limite de sobrecarga da biblioteca foi mantido.

O teste `python3 tests/e2e.py build/test/test_game --overload` passou na biblioteca de lançamento. Ele instalou a camada numa pasta pessoal vazia, iniciou pelo wrapper, detectou sobrecarga e mudou a frequência informada durante a execução. O jogo voltou a interpolar em 30,0 → 39,7 FPS a 40 Hz. Desativar a geração produziu 30,0 → 30,0 FPS. O modo manual limitado a 20 FPS produziu 20,0 → 40,0 FPS. A sobreposição e a consulta ao processo também passaram.

Executei o teste portátil com uma conta sem privilégios e o plugin já instalado na pasta pessoal. A cena registrou 20,0 → 20,0 e 60,0 → 60,0 FPS sem interpolação em 1280×800. A 480×270 e 40 Hz, registrou 30,0 → 40,0 FPS com seis janelas em `fill` após o aquecimento. Também testei uma pasta com espaços e um executável sem o bit de execução após a extração.

Os pacotes foram extraídos e comparados no Linux e no Windows. Os 21 arquivos do plugin e os 9 do teste têm o mesmo conteúdo e os mesmos modos Unix entre as duas montagens. A recompilação a partir do ZIP de fontes, em outro diretório e com as dependências fixadas, produziu a mesma biblioteca e o mesmo executável da cena, byte por byte.

## O que conferir no seu Deck

1. Em modo Desktop, execute o [teste portátil](bench/LEIA-ME.md) a 60 Hz. Leia as janelas em `fill`, `native`, `slow` e `busy`, além da taxa de entrada efetiva. A cena não reproduz a carga de um jogo comercial.
2. Em modo Jogo, use um trecho repetível e mantenha resolução, qualidade, energia e frequência constantes. Compare a geração desligada, o perfil dinâmico e, em jogos DXVK, a opção de fila curta após reiniciar.
3. Use **Exportar diagnóstico** para confrontar as taxas reais e os tempos da camada. Se a taxa de quadros reais cair, diminua a carga gráfica ou desligue a fila curta.
4. Para medir o atraso físico, filme o controle e a tela juntos em alta velocidade. Repita pelo menos 30 ações por perfil no mesmo trecho, conte os quadros até a primeira reação e converta-os para milissegundos. Veja [a orientação de medição](README.md#leitura-das-métricas).
