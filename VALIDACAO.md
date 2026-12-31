# ZeroFG .17 · recuperação da fila a 60 Hz

**Pré-lançamento para teste no Steam Deck.** A referência é a `v0.6.0-deck.16` (`d05c073`). A .17 ainda não foi medida no aparelho. Os dados públicos desta comparação vêm de testes sintéticos. Os lotes pessoais, os dados de rede e o pareamento ficam fora da distribuição.

## O que orientou a mudança

Nos lotes da .16, perto de 30 FPS reais, houve melhora após reiniciar o jogo com fila curta no mesmo trecho. As quedas abaixo de 28 FPS concentraram boa parte dos intervalos longos. A geração na GPU custava pouco em relação ao tempo até a CPU observar a conclusão, e muitas omissões eram intencionais. O sinal de fila curta indica o pedido feito no lançamento. Não confirma a profundidade da fila do jogo. O último lote sozinho não isola o efeito desse ajuste.

- Em **Real primeiro**, com limite fixo a 60 Hz, a thread que confirmou a conclusão pode enviar uma previsão já atrasada quando o real já foi enviado e esse é o único trabalho pendente. Isso evita acordar uma segunda thread nessa situação.
- Na primeira pausa por fila, após 150 ms, cinco apresentações de reais bem espaçadas com retornos rápidos podem antecipar a retomada. As pausas por GPU, por exibição ou por falhas recorrentes conservam a proteção. Depois de carregamentos, a camada pode reconstruir o histórico de movimento quando os reais se regularizam.
- Perto de 30 FPS, com pedido de fila curta, fase estável e retorno rápido, a margem da estimativa FIFO pode aumentar até 0,75 ms uma vez a cada oito ciclos. A fila curta continua opcional e o lançador preserva ajustes externos.
- O receptor .17 separa os motivos das omissões, os tempos de preparação e de conclusão observada, os intervalos real → extra e extra → real e os envios atrasados feitos diretamente. A janela muda com o limite, a resolução ou a preferência de fila. [Atualize o receptor antes da coleta](receiver/LEIA-ME.md#atualizar-o-receptor) para conservar esses campos. Receptores antigos recebem a projeção compatível.

## Agendador determinístico

[Resultados completos](validacao/fixo-60-v17.csv). Mesmo `bench/fixed.cpp` para os dois cabeçalhos do agendador, 16 fases de 60 s úteis por combinação, três modos de retorno de exibição e 19 cenários. Nas 48 combinações dos 16 cenários anteriores, os resultados permaneceram iguais. A tabela mostra `feedback=1`. Os envios incluem reais e previsões. Não houve interpolação nesses casos.

| Cenário | Reais/s | Envios/s .16 → .17 | Intervalos acima de 33,33 ms/min .16 → .17 | Segundos com ≥58 envios .16 → .17 |
|---|---:|---:|---:|---:|
| 30 fixos | 30,00 | 60,00 → 60,00 | 0 → 0 | 960 → 960 |
| 40 fixos | 40,00 | 60,00 → 60,00 | 0 → 0 | 960 → 960 |
| Fila ocupada a 30 | 30,00 | 55,135 → 57,862 | 147,25 → 65,69 | 704 → 704 |
| Carregamento a 30 | 29,13 | 56,416 → 56,549 | 92,50 → 88,75 | 768 → 768 |
| Conclusão em 27 ms a 30 | 30,00 | 59,908 → 59,944 | 3,06 → 1,88 | 960 → 960 |

Em `queue30`, o teste ocupa a vaga de geração em oito de cada 240 quadros, mantendo o retorno rápido dos reais. A .17 recuperou a geração antes e passou de 25,135 para 27,863 previsões/s. O p95 simulado do real na FIFO subiu de 20,595 para 20,662 ms. O total de segundos com pelo menos 58 envios ficou igual. Em `load30`, nove intervalos de 60 ms a cada 240 quadros simulam um carregamento. Em `tail30`, a GPU custa 1,3 ms e a conclusão chega em 27 ms. Mesmo perto de 60 envios/s, as duas versões ainda tiveram 1.800 intervalos acima de 25 ms por minuto. Uma média alta pode esconder alternância entre intervalos longos e curtos.

## Camada Vulkan em Linux

[Resultados por execução](validacao/atraso-60-v17.csv). Debian 13 em QEMU/WHPX, 8 CPUs virtuais, Xvfb, Mesa lavapipe 25.0.7 e `LP_NUM_THREADS=6`. O QEMU registrou avisos de configuração de registrador. O impacto nos tempos é desconhecido. A camada de teste recebeu um sinal sintético de pedido de fila curta, sem Proton. O monitor é simulado. Cada linha considera cinco segundos simulados, de 2 a 7 s, com tempo dilatado 3× em A e 4× em B e C. Os campos `final_*` descrevem a última janela. Nenhuma dessas janelas finais registrou repetições. A ocupação FIFO é uma simulação separada.

O cenário de picos usa uma espera artificial de 27 ms com acréscimo de 9 ms a cada 23ª submissão elegível da camada. B executou .17 antes da .16 e C inverteu a ordem. O p95 do real mede da entrada na camada até a chamada ao driver.

| Rodada | Cenário | Envios/s .16 → .17 | p95 do real em ms .16 → .17 | Intervalos acima de 33,33 ms .16 → .17 |
|---|---|---:|---:|---:|
| A · 480×270 | 30, picos | 56,4 → 58,4 | 0,070 → 0,050 | 13 → 6 |
| A · 480×270 | 40, espera constante | 59,6 → 59,6 | 2,409 → 2,387 | 0 → 0 |
| B · 1280×800 | 30, picos | 58,6 → 58,2 | 0,180 → 0,137 | 7 → 9 |
| C · 1280×800 | 30, picos | 58,0 → 58,4 | 0,835 → 0,204 | 11 → 6 |

A rodada A da .16 teve uma pausa atípica de 201,44 ms. Em 1280×800, a média de B e C foi 58,3 envios/s nas duas versões, com 30 reais/s e 28,3 previsões/s. O p95 de envio do real caiu nas duas rodadas, mas duas amostras curtas não estabelecem ganho sustentado. A .17 ainda teve cerca de 150 intervalos acima de 25 ms por 5 s com os picos. Sem atraso artificial, em 480×270, a .17 enviou 150 reais + 150 previsões a 30 e 200 reais + 100 previsões a 40, sem intervalos acima de 25 ms no recorte.

## Verificações e limitações

- Passaram os testes unitários C++, 91 testes Python do plugin, 11 da camada e 27 testes Node, a verificação de tipos e o build. O transporte local foi testado com TLS e formatos legados. Os ZIPs foram conferidos com SHA-256 e os metadados de atualização da .16 para a .17 foram simulados.
- Com o validador Khronos 1.4.309, o teste `deck-cap-tail-40` deixou de avançar nas duas versões e foi interrompido. A causa permanece em aberto. Com 1.4.363 na .17, passaram os seis casos de sincronização com atraso, picos, aquisição, vaga ocupada, perda da previsão e recuperação. Em `deck-cap-burst-30`, a primeira tentativa ativou a proteção de GPU (p95 de 34,17 ms) e falhou na exigência de geração ativa. A repetição nas mesmas condições passou sem mensagens do validador.
- O teste de integração do ZIP de produção a 480×270 passou na segunda execução, incluindo geração dinâmica a 44 FPS, mudanças de previsão, desativação e limite manual. Na primeira, a espera pelo estado limitado expirou, embora a leitura final já indicasse 20 reais e 38 envios/s. O teste portátil sem dilatação de tempo com limite de 30 durante 9 s registrou 60,01 envios úteis/s, 6 de 6 janelas a pelo menos 58/s e nenhuma lacuna acima de 25 ms. Todas as seis usaram movimento simplificado.

## Próximo teste no aparelho

Compare o mesmo trecho a 60 Hz, com **Real primeiro**, limite de 30 e fila curta como no último lote da .16. Comece em 1280×800 e depois altere somente a resolução interna para 1152×720 mantendo a saída em 1280×800. Reinicie o jogo ao mudar a fila curta. Separe janelas perto de 30 das quedas abaixo de 28. Compare a fração de segundos com pelo menos 58 envios úteis, as lacunas acima de 25 e 33,33 ms, os motivos de omissão e a assimetria real → extra → real. Repita a 40 com perfil separado.

Os ensaios medem chamadas ao driver. Eles não determinam quantos quadros o Gamescope exibiu, a latência do botão à tela, o consumo no Deck ou a qualidade visual em movimento.

# ZeroFG .16 · resposta do quadro real com geração atrasada

**Pré-lançamento para teste no Steam Deck a 60 Hz.** A referência é a tag `v0.6.0-deck.15` (`248ed80`). O objetivo é manter o quadro real responsivo quando o tempo de conclusão observado pela CPU excede o orçamento entre apresentações. A .16 ainda não foi medida no aparelho. Esta página contém as medições sintéticas. Os arquivos do receptor e os dados de pareamento permanecem fora do repositório.

## O que muda na fila

1. Com Real primeiro e teto de 30 ou 40, um quadro real pode chegar antes do término do extra anterior. Se apenas esse trabalho está pendente e o novo real não precisa de um extra nem de espera programada, o pedido mantém sua posição na fila. O trabalhador libera o real assim que o trabalho anterior já passou para a fila de apresentação. O driver espera o semáforo da cópia, como no caminho direto. O jogo verifica a fence antes de reutilizar os recursos. Os extras continuam aguardando sua própria fence na CPU.
2. A 40 reais, um atraso curto no segundo real do par pode levar a estimativa de ocupação além do ciclo seguinte. A .16 só ajusta a margem na decisão imediatamente posterior a esse real, com ritmo próximo de 40, fase confirmada e retorno em até 4,5 ms. A tolerância total fica limitada a um quarto de ciclo, cerca de 4,17 ms. A camada mantém as verificações de sobrecarga e a ordem dos envios.
3. Para quedas a 25–26 reais, a previsão pode continuar até a média de 40 ms com limite fixo. Um par acima de 40 ms continua inelegível para previsão. A 26 reais, o máximo com um extra por par é 52 envios/s. Esse trecho usa extrapolação onde a .15 podia usar interpolação. Conferir contornos, partículas e oclusões no aparelho.

## Comparação controlada

[Dados das execuções Vulkan](validacao/atraso-60-v16.csv). Linux Debian 13 em QEMU/WHPX, 8 CPUs virtuais, Xvfb e Mesa lavapipe 25.0.7, usando a mesma cena e o mesmo monitor sintético dos dois lados. O QEMU registrou avisos de configuração de registrador. A influência nos tempos é desconhecida. Os testes gráficos foram serializados. A GPU é simulada por software, com variação de carga entre rodadas.

O monitor de teste atrasa a notificação de conclusão até pelo menos 27 ms após o envio do trabalho. Em `burst-30`, adiciona 9 ms a cada 23ª submissão elegível da camada com fence. Os comandos Vulkan continuam executando e um trabalho que leve mais tempo ainda precisa terminar. A carga injetada reproduz uma condição de espera possível. As estatísticas agregadas do receptor não permitem reconstruir uma partida. O monitor atribui ciclos FIFO por horário de envio e não mede o que o Gamescope exibiu.

Cada linha usa os envios no intervalo de 2 a 7 segundos simulados a partir da primeira apresentação. Um segundo simulado dura três segundos de relógio na rodada A de 480×270 e quatro nas rodadas B e C de 1280×800. As lacunas incluem o intervalo que termina no primeiro envio do recorte. O p95 mede a entrada do real na camada até a chamada de apresentação ao driver. `overlaps` conta reais que chegaram antes da conclusão da previsão imediatamente anterior. `overlap_submit_ms` é o tempo mediano até o envio desses reais. As colunas `final_*` descrevem a última janela da execução. A ocupação FIFO usa os dois terços finais do rastro.

| Resolução | Limite e cenário | Envios/s .15 → .16 | P95 real em ms .15 → .16 | Lacunas >25 ms | Lacunas >33,33 ms |
|---|---|---:|---:|---:|---:|
| 480×270 (A) | 30, espera constante | 59,0 → 59,6 | 0,142 → 0,055 | 151 → 150 | 1 → 1 |
| 480×270 (A) | 30, picos | 57,4 → 58,0 | 27,049 → 0,160 | 141 → 150 | 10 → 7 |
| 480×270 (A) | 30, queda para 26 | 51,6 → 52,0 | 27,304 → 0,058 | 130 → 130 | 130 → 0 |
| 480×270 (A) | 40, espera constante | 50,0 → 59,6 | 27,340 → 2,452 | 98 → 99 | 0 → 0 |
| 1280×800 (B) | 30, picos | 57,8 → 52,2 | 27,044 → 0,468 | 145 → 151 | 12 → 19 |
| 1280×800 (B) | 30, queda para 26 | 51,6 → 52,0 | 27,897 → 0,129 | 130 → 130 | 130 → 0 |
| 1280×800 (B) | 40, espera constante | 50,0 → 59,6 | 28,157 → 3,175 | 98 → 99 | 0 → 0 |
| 1280×800 (C) | 30, picos | 58,8 → 58,4 | 0,191 → 0,131 | 144 → 150 | 6 → 7 |

**Queda para 26 com teto de 30.** Em 1280×800, ambas enviaram os 130 reais do recorte. A .15 enviou mais 128 interpolações. A .16 enviou 130 previsões. O p95 do tempo de envio do real caiu de 27,897 para 0,129 ms. As 130 lacunas acima de 33,33 ms desapareceram, mas as 130 acima de 25 ms continuaram. O maior intervalo da .16 foi de 28,609 ms.

**Teto de 40.** Na rodada B, a .16 manteve 200 reais e entregou 98 previsões em cinco segundos. A .15 teve os mesmos 200 reais e 50 interpolações. A ocupação do FIFO simulado passou de 259/309 para 313/314. A cadência de envio continuou irregular. O desvio quadrático médio em relação a 16,67 ms aumentou de 10,579 para 11,883 ms. Os 59,6 envios/s da .16 não asseguram 60 imagens distintas por segundo na tela.

**Teto de 30 com picos.** Na rodada B a .16 acionou a proteção de GPU durante a execução (17,76 ms de p95 de geração naquele momento). A taxa caiu para 52,2 envios/s. Na repetição em ordem inversa (C) não houve pausa e a diferença caiu para 0,4 envio/s a favor da .15. Nas duas rodadas os reais que chegaram com previsão pendente ficaram menos tempo na camada. Em C a mediana desses casos passou de 27,037 ms (6 casos) para 3,001 ms (5 casos). A amostra é pequena. O p95 de todos os reais pode nem incluir esses episódios. Não há evidência de ganho consistente de vazão a 30 com picos. Na rodada A a .15 também teve uma pausa de GPU em `tail-30` (35,89 ms). Os p95 finais no CSV cobrem apenas a última janela de cada processo.

## Pacotes e controles

[Resultados dos ZIPs de teste](validacao/producao-60-v16.csv). A biblioteca de produção rodou sem a espera injetada e sem dilatação do tempo. Em 1280×800, o renderizador por software saturou nas seis execuções. A mediana dos p95 de geração variou de 26,85 a 38,93 ms por execução. Ambas as versões pausaram a geração por custo de GPU. Nenhuma das 42 janelas de um segundo atingiu 58 envios úteis/s. A .15 fez 30,86 e 31,27 envios úteis/s nas duas execuções com teto de 30, e a .16 fez 30,85 nas duas. A 40, foram 40,85 e 40,87, respectivamente. Esses valores caracterizam o limite deste ambiente. Os custos e o comportamento do Steam Deck precisam ser medidos nele.

O teste portátil usou `LP_NUM_THREADS=6` e `xvfb-run -a python3 medir.py --limite 30 --size 1280x800 --segundos 10`, substituindo 30 por 40 nos testes correspondentes. A coluna `order` numera as execuções de cada teto na ordem do teste. A sequência foi .15/30, .16/30, .16/40, .15/40, .16/30 e .15/30. Para extrair os dados, use `python3 bench/summarize_fixed.py production 15:arquivo1.json 16:arquivo2.json` com os caminhos em ordem cronológica. No controle portátil de 9 s a 480×270 e teto de 30, a .16 registrou 60,01 envios úteis/s e 6 de 6 janelas com pelo menos 58/s.

- Sem atraso injetado, a biblioteca instrumentada da .16 a 480×270 e escala de tempo 3 enviou 299 quadros em 5 s simulados a 30 e 300 a 40. O ensaio determinístico do agendador conservou os resultados da .15 nas 48 linhas anteriores.
- Passaram os testes unitários C++, 90 testes Python do plugin, 11 da camada e 26 testes Node, a verificação de tipos e o build. Seis cenários Vulkan passaram com validação de sincronização Khronos, abrangendo atrasos, picos, aquisição, reutilização, perda de previsão e recuperação.
- O teste de integração do plugin extraído do ZIP cobriu previsão, interpolação, desligamento e limitação. Os arquivos foram conferidos por SHA-256 e o atualizador reconheceu uma resposta simulada para a .16 com o hash real do pacote. A instalação no Steam Deck e o retorno à .15 pelo ZIP ainda precisam de confirmação no aparelho.
- O teste não inclui uma partida real, troca de resolução no aparelho, menu do Steam, contagem de descartes no Gamescope ou avaliação visual das previsões a 25–26 FPS. Nenhum shader foi alterado.

## Como reproduzir

Compile a biblioteca de teste de cada revisão com as mesmas dependências. Use a cena, o monitor de teste e o executor da .16 em ambas. Passe a cada execução um diretório separado para os rastros. No caso da .15, os testes novos podem retornar falha de propósito ao detectar a espera pela fence ou o modo de interpolação antigo. Confira também o código de saída do processo Vulkan e os dados da cena.

```sh
for ver in 15 16
do
  for caso in burst-30 dip-26 tail-40
  do
    xvfb-run -a python3 layer/tests/run.py "v$ver" --x11 --only "deck-cap-$caso" \
      --time-scale 4 --cap-size 1280x800 --keep "hd$ver"
  done
done
python3 bench/summarize_fixed.py trace --cap burst-30 15:B:hd15 16:B:hd16
```

Para a rodada A, use `--time-scale 3 --cap-size 480x270` e inclua `tail-30`. A rodada C inverte a ordem das versões para `burst-30`. Para validar a sincronização, use `--validation` seguido do diretório do manifesto Khronos.

**No Steam Deck**, compare primeiro as versões a 1280×800 no mesmo trecho a 30 reais, antes de mudar para 1152×720. Mantenha o limitador do Steam e do jogo desligados, Real primeiro e 60 FPS dinâmicos ligados. Separe as sessões. Além dos FPS úteis, compare as lacunas, as pausas, a qualidade dos movimentos e as distribuições do tempo de envio do real. O receptor mede janelas amostradas. Para confirmar a exibição de cada extra e a latência do botão até a tela ainda é necessária medição externa.

# ZeroFG .15 · limites de 30 e 40 reais a 60 Hz

**Versão candidata a teste no aparelho.** Comparei a tag `v0.6.0-deck.14` (`83dcea4`) com a .15 nas mesmas cenas. O [plano de otimização](PLANO-0.6.0-deck.15.md) registra a auditoria, as referências e as decisões sobre fila e latência. O receptor local tinha zero amostras. Não havia uma captura do Trails para analisar. Nenhuma medição abaixo vem de um Steam Deck.

**O que os números contam.** O jogo entrega reais à camada. Um extra pode ser uma previsão feita depois do real ou uma interpolação que o antecede. Um plano pode ser cancelado antes do envio. As chamadas de apresentação são envios ao driver. A taxa útil exclui repetições sinalizadas. A API pode confirmar reais em alguns ambientes, sem informar o destino de cada extra. Descartes pelo Gamescope, quadros distintos efetivamente exibidos e tempo do botão à tela são desconhecidos. `submit_p95_ms` mede da entrada na camada ao envio do real. `layer_p95_ms` também inclui a espera do limitador.

## Comparação do agendador

[Resultados de todas as condições](validacao/fixo-60-v15.csv) · [Código do ensaio](bench/fixed.cpp). A tabela usa confirmações contínuas simuladas, na ordem **.14 → .15**. Cada par de colunas conta 16 fases de tela, 6 s de aquecimento e 60 s úteis por fase. O percentual usa todas as 960 janelas de um segundo, incluindo as com travadas. Os valores são determinísticos e não constituem amostras independentes de 960 partidas.

| Cenário | Envios/s | Segundos com ≥58/s | Lacunas >25 ms/min | Lacunas >33,33 ms/min |
|---|---:|---:|---:|---:|
| 30 fixos | 60 → 60 | 960 → 960 | 0 → 0 | 0 → 0 |
| 40 fixos | 59,999 → 60 | 960 → 960 | 620,31 → 58,31 | 0 → 0 |
| 27–30 | 56,862 → 57,233 | 479 → 480 | 22,25 → 0 | 19,50 → 0 |
| 33–40 | 59,974 → 59,972 | 960 → 960 | 696,06 → 695,50 | 0 → 0 |
| 13/37 ms | 60 → 60 | 960 → 960 | 1.200 → 0 | 0 → 0 |
| 30/40 a cada nove reais | 59,447 → 59,442 | 960 → 960 | 337,12 → 337,44 | 37,31 → 37,94 |
| GPU cara a 30 | 57,148 → 57,148 | 854 → 854 | 171,12 → 171,12 | 84,44 → 84,44 |
| GPU cara a 40 | 59,872 → 59,996 | 950 → 960 | 622,06 → 40,38 | 0 → 0 |
| Travadas de 50, 75 e 100 ms a 30 | 58,117 → 59,033 | 752 → 784 | 95,25 → 40,25 | 51 → 24,75 |
| Troca Livre / 30 / 40 | 59,875 → 59,617 | 850 → 848 | 257,06 → 77,81 | 17,56 → 17,50 |
| Renderização equivalente a 27–32 antes do teto de 30 | 57,274 → 57,476 | 544 → 538 | 16,56 → 3,88 | 9,88 → 0,88 |
| Renderização equivalente a 38–44 antes do teto de 40 | 59,975 → 59,976 | 960 → 960 | 861,56 → 808,81 | 0 → 0 |

| Cenário | Desvio RMS de 16,67 ms | 1% low (FPS) | 0,1% low (FPS) | P95 do real até o ciclo FIFO simulado |
|---|---:|---:|---:|---:|
| 30 | 0,396 → 0,352 ms | 56,02 → 56,46 | 55,34 → 55,89 | 21,23 → 21,18 ms |
| 40 | 5,924 → 5,175 ms | 38,32 → 39,07 | 37,98 → 38,35 | 20,45 → 20,07 ms |
| 27–30 | 2,809 → 1,590 ms | 28,80 → 47,31 | 22,24 → 46,47 | 41,05 → 19,84 ms |
| 13/37 ms | 9,731 → 2,983 ms | 31,63 → 46,91 | 31,27 → 46,42 | 23,26 → 23,26 ms |
| Travadas | 4,144 → 3,548 ms | 21,79 → 22,04 | 11,99 → 11,99 | 20,20 → 20,19 ms |

Os lows usam o inverso do intervalo médio dos piores 1% e 0,1% dos envios, arredondando a quantidade para cima. O RMS usa todos os intervalos, inclusive os curtos. A queda no número de intervalos acima de 25 ms a 40 tem um efeito de limiar importante. Mudar de 25,1 para 24,9 ms já retira uma ocorrência. O desvio RMS caiu 12,6% e o 1% low continua perto de 39. **60 envios/s a 40 reais não equivalem a intervalos uniformes.**

- **30 reais.** A .15 conserva 30 previsões/s. A 27–30, a .14 mandou 28,600 reais, 19,535 previsões e 8,727 interpolações por segundo. A .15 mandou 28,617 reais e 28,617 previsões, sem intercalação que segurasse o real. As retenções planejadas caíram de 8.378 para zero. Com apenas um extra por par, 27 reais permitem até 54 envios/s. O teto de 30 mantém a proteção em três estouros consecutivos do orçamento de GPU.
- **40 reais.** Foram 20 previsões/s. Com a entrada a 35 ou 38, ambas preservaram 25 e 21,995 previsões/s respectivamente. A variante que adiantava o retorno sem conhecer a fase piorava o p95 FIFO de 27,538 para 28,647 ms e foi descartada. A primeira implementação com fase deixava uma fonte muito rápida escapar do teto e chegar a 45 reais. O relógio corrigido conserva o prazo do par de 50 ms. O teste de regressão cobre 400 retornos rápidos e o caso `fast40` manteve 40 reais.
- **Dependência da fase.** Com confirmações contínuas, as lacunas acima de 25 ms a 40 caíram 90,6%. Com confirmações intermitentes passaram de 616,75 para 241,81/min e os envios caíram de 59,983 para 59,970/s. Sem confirmações passaram de 614,12 para 609,50/min. A antecipação de até 1,15 ms fica desabilitada nessa condição.
- **Mudanças de regime.** Na troca de teto, o p95 FIFO simulado caiu de 92,72 para 48,21 ms. Houve perda de 0,258 envio/s e mais ciclos FIFO vazios, de 102 para 370. A alternância rápida entre 30 e 40 também piorou um pouco. Após travadas, 784/960 segundos atingiram 58 envios, longe da meta de 99%. Com carga de 27–32, as lacunas diminuíram mas seis janelas a menos chegaram a 58.
- **Trails.** No teste com custo de renderização variável entre 38 e 44 antes do limitador, a saída da .15 combinou 38,408 reais e 21,568 extras/s. O replay não reproduziu os 43–46 envios observados no jogo. Isso não exclui bloqueio do compositor, custos do jogo ou indisponibilidade de imagens.

### Hipóteses e limites do modelo

O ensaio executa os cabeçalhos de cada versão. O relógio limita a próxima iteração depois da chamada de apresentação em 30, 40, `fast40`, carga de GPU, travadas, troca de teto e `render*`. Em `render*`, varia o custo antes da entrada na camada, com ruído de ±0,6 ms. Os demais casos injetam tempos de chegada já definidos. O modelo usa fila ordenada, corte de 3,5 ms, custo de geração entre 5 e 8 ms, ruído de despertar até 0,2 ms e a mesma sequência de números pseudoaleatórios por fase. As rajadas de GPU usam 24 entradas de 15 ms e 12 de 18 ms a cada 300 entradas. Os custos impostos não diminuem quando o shader ou a grade mudam. A simulação não modela a competição completa com o jogo nem a sincronização interna do driver.

No CSV, `feedback` vale 0 sem confirmação, 1 com confirmação ou 2 com interrupções de 45 em 150 entradas. `fifo_empty` conta ciclos simulados vazios. A 30 fixos houve zero na .14 e um na .15. `latest_replaced_real` e `latest_replaced_extra` simulam uma política alternativa que mantém apenas o envio mais recente disponível no corte. A 40 com confirmação, os extras substituídos caíram de 1.941 para 1.305, mas a 30 os reais substituídos aumentaram de 35 para 110. Esses valores não são descartes medidos e não podem ser subtraídos da saída FIFO.

## Vulkan em Linux, no PC

Debian 13 virtualizado, 8 CPUs virtuais, X11/Xvfb, lavapipe Mesa 25.0.7 e LLVM 19.1.7. O próprio processador executa a carga de GPU. Os testes gráficos foram serializados. O QEMU registrou avisos do WHPX sobre interrupção e configuração de registrador. O efeito nos tempos é desconhecido. A máquina virtual encerrou normalmente. O mesmo compilador Zig 0.16.0, alvo Linux x86-64 glibc 2.31, glslang 16.7.0 e dependências do projeto foram usados nas duas versões. A cena de produção é a mesma, sem relógio de teste. O ensaio portátil usa o mesmo `medir.py` da .15 dos dois lados, com a taxa da cena livre e apenas o limite da camada.

### Bibliotecas de produção sem confirmação de fase

[Rodadas individuais](validacao/producao-60-v15.csv). São médias das medianas de taxa real por rodada e taxas úteis calculadas pelo tempo observado. A duração solicitada define a quantidade de reais da cena. O cálculo descarta as duas primeiras leituras e inclui as pausas de proteção. A comparação usa a média aritmética das taxas úteis por execução. O denominador da meta considera janelas de 900–1.100 ms normalizadas por sua duração. Não houve repetição registrada.

| Resolução e duração | Teto | Reais/s | Úteis/s | Janelas ≥58 | Lacunas >25 ms/min | Lacunas >33,33 ms/min |
|---|---:|---:|---:|---:|---:|---:|
| 480×270, duas de 9 s | 30 | 30,0 → 30,0 | 55,34 → 52,51 | 8/12 → 8/12 | 280,25 → 474,86 | 132,73 → 237,43 |
| 480×270, duas de 9 s | 40 | 40,0 → 40,0 | 59,86 → 60,07 | 12/12 → 12/12 | 350,76 → 631,16 | 9,88 → 0,00 |
| 1152×720, duas de 16 s | 30 | 30,0 → 30,0 | 30,81 → 31,15 | 0/26 → 0/26 | 1752,98 → 1739,07 | 901,44 → 878,63 |
| 1152×720, duas de 16 s | 40 | 40,0 → 40,0 | 41,95 → 42,30 | 0/26 → 0/26 | 1131,35 → 1088,84 | 6,82 → 6,84 |

**Sob saturação a 1152×720, nenhuma das duas versões atingiu 58 úteis/s em qualquer janela avaliada.** As duas conservaram as medianas de 30 e 40 reais. O custo típico da geração ultrapassou um ciclo de tela e a proteção deixou passar a maior parte dos reais sem gerar extras. Não atribuo ganho às pequenas diferenças entre versões nessa condição. A 480×270 houve regressão de 2,83 envios úteis/s a 30. A 40 a taxa útil se manteve perto de 60, mas houve mais lacunas acima de 25 ms e menos acima de 33,33 ms.

| Teto e versão em 1152×720 | Decisões de extra | Extras enviados | Sem histórico | Perdidos por fila | Omitidos intencionalmente | Reais sob proteção de GPU |
|---|---:|---:|---:|---:|---:|---:|
| 30, .14 | 29 | 21 | 7 | 1 | 0 | 764 |
| 30, .15 | 40 | 30 | 10 | 0 | 0 | 751 |
| 40, .14 | 72 | 51 | 4 | 2 | 15 | 921 |
| 40, .15 | 88 | 60 | 4 | 1 | 23 | 884 |

Não houve perda classificada como imagem indisponível ou recusa do driver nesses recortes. O total de extras enviados corresponde às previsões registradas. As perdas de oportunidades antes do envio não medem descarte pelo Gamescope. Os contadores `real_direct` cobrem apenas o caminho de envio direto com histórico, sem os reais que passaram durante a pausa.

A 1152×720 a ordem foi .14, .15, .15, .14 e a 480×270 foi .15, .14, .14, .15. Em cada resolução inverti a ordem dos tetos na segunda metade. O custo oscilou ao longo dos testes. Antes da correção final do horizonte de movimento, duas séries em 1152×720 a 30 passaram de 45,82 para 37,86 úteis/s e de 31,15 para 31,14. O desempenho dessa máquina virtual não permite prever a taxa no Deck. Não alterei a proteção de três estouros para forçar os 60.

[Consumo no ambiente de teste](validacao/custo-60-v15.csv) nas mesmas rodadas, usando `wait4` para o processo do teste portátil e seus filhos. A utilização de CPU é o tempo de CPU dividido pelo tempo de parede, expresso em núcleos. RSS é o maior pico residente observado nos processos. Os tempos de geração e envio são médias dos p95 medianos de cada rodada. A última coluna soma janelas com grade de movimento reduzida em atividade.

| Resolução | Teto | CPU em núcleos | Pico RSS (MiB) | Geração (ms) | Envio real (ms) | Grade reduzida |
|---|---:|---:|---:|---:|---:|---:|
| 480×270 | 30 | 1,38 → 1,07 | 155,2 → 154,3 | 15,45 → 18,74 | 0,210 → 0,185 | 1 → 3 |
| 480×270 | 40 | 1,12 → 0,86 | 146,6 → 154,3 | 16,07 → 12,61 | 0,200 → 0,165 | 0 → 6 |
| 1152×720 | 30 | 0,30 → 0,31 | 195,3 → 195,3 | 25,58 → 22,53 | 1,030 → 0,405 | 2 → 3 |
| 1152×720 | 40 | 0,44 → 0,44 | 187,4 → 194,9 | 24,84 → 24,13 | 0,660 → 0,425 | 2 → 4 |

A CPU inclui a renderização por software e o script. Uma queda de uso durante uma pausa de proteção não demonstra ganho de eficiência. O custo em RDNA 2, o consumo de energia e a memória gráfica continuam desconhecidos.

**Teste de isolamento.** A variante com mudança na composição substituía índice linear e divisão por coordenadas locais e encerrava o cálculo se as cores fossem iguais. Nas duas rodadas de 20 s a 30 em 1152×720 a média caiu de 39,01 na .14 para 32,71 nessa variante. Em [seis rodadas de 16 s](validacao/composicao-60-v15.csv), comparei controle, agendador novo com composição original e agendador novo com composição experimental, e repeti em ordem inversa. Com o agendador novo, a média foi de 43,20 com o shader original e 35,77 com o experimental. O controle ficou em 44,42. As colunas de busca e composição usam a mediana dos p95 disponíveis com a grade reduzida, incluindo aquecimento. A variação foi grande. Retirei a alteração do shader e refiz os pacotes e os testes finais. O orçamento de busca por par permanece na camada.

### Rastros de apresentação com monitor simulado

[Chamadas ao driver](validacao/vulkan-60-v15.csv). Biblioteca com instrumentação, 480×270 nas rodadas A e B, 1152×720 em HD e HD2, 8 segundos simulados por caso. Nessas quatro rodadas, cada segundo simulado dura três segundos de parede. O recorte vai do segundo 2 inclusive ao 7 exclusivo a partir do primeiro envio. Cada intervalo pertence à janela onde termina. A coluna `final_*` usa o último relatório. Em cinco segundos, o 0,1% low representa um único intervalo. A cena e o monitor de teste conferem a ordem real/extra e a validade dos prazos independentemente dos contadores da camada.

| Rodada | Teto | Reais + previstos .14 → .15 | Lacunas >25 ms .14 → .15 | Máximo .14 → .15 |
|---|---:|---:|---:|---:|
| A | 30 | 144 + 130 → 150 + 149 | 15 → 1 | 247,048 → 33,329 ms |
| B | 30 | 150 + 150 → 150 + 150 | 0 → 0 | 16,761 → 16,791 ms |
| A | 40 | 200 + 100 → 199 + 100 | 44 → 7 | 25,194 → 25,073 ms |
| B | 40 | 200 + 100 → 200 + 100 | 60 → 0 | 25,170 → 23,952 ms |
| HD | 30 | 150 + 150 → 150 + 149 | 0 → 1 | 17,371 → 33,354 ms |
| HD2 | 30 | 150 + 150 → 150 + 150 | 0 → 0 | 17,451 → 17,236 ms |
| HD | 40 | 200 + 100 → 200 + 100 | 51 → 5 | 25,552 → 25,087 ms |

Na rodada A da .14 a 30 houve uma pausa de 247 ms durante a preparação do ambiente. Mantive a medição e não atribuo essa diferença à .15. Na B houve 150 reais e 150 extras em ambas. Em HD faltou um extra a 30 na candidata. Em HD2, o desvio RMS caiu de 0,176 para 0,064 ms. A 40, o padrão de melhora com fase estável aparece nas duas resoluções. Os p95 de envio dos reais nessas medições ficaram entre 0,051 e 0,167 ms simulados.

O monitor FIFO atribuiu um envio a cada ciclo nos dois terços finais de cada sequência, recorte diferente dos cinco segundos usados na tabela. As colunas `sim_fifo_occupied` e `sim_fifo_cycles` só descrevem o monitor simulado. As execuções finais da .15 foram repetidas depois das da .14 com o mesmo cenário e configuração, sem intercalar a ordem neste teste de depuração. Uma variante intermediária da .15 a 30 em HD teve 269 envios e 292/323 ciclos ocupados, enquanto a repetição teve 300 envios e 312/313 ciclos. A carga do ambiente afeta inclusive esses testes.

**Sincronização.** Em 2× com a camada de validação Khronos 1.4.370 e validação de sincronização, passaram os limites de 30 e 40 e a aquisição nas duas versões. Na .15 passaram também HUD, recuperação a 30 e indisponibilidade de um trabalho em voo. A versão 1.4.309 do Debian excedeu 48 s em ambos os limites na .14 e na variante da .15 com shader experimental. No teste de aquisição dessa variante, acusou `WRITE_AFTER_PRESENT` numa execução e passou na repetição. A .14 passou na aquisição. A [correção de rastreamento de apresentações no validador](https://github.com/KhronosGroup/Vulkan-ValidationLayers/pull/13248) é relevante para a investigação. A causa exata do alerta e dos tempos excedidos não foi isolada. A versão nova foi carregada só no processo de teste. Nenhuma proteção de sincronização foi removida.

### Foco, mudanças e compatibilidade

[Transições completas](validacao/trocas-60-v15.csv) com [script de troca](bench/switch.py). A fonte de 90 FPS em 480×270 passou por seis etapas de seis segundos, no mesmo processo para cada biblioteca de produção. As medianas das quatro leituras a partir de 2 s em cada etapa foram as seguintes.

| Etapa | .14 reais → envios/s | .15 reais → envios/s |
|---|---:|---:|
| Livre | 60 → 60 | 60 → 60 |
| Limite de 40 | 40 → 60 | 40 → 59,75 |
| Sinal do menu | 40 → 40 | 40 → 40 |
| Retomada | 40 → 60 | 40 → 60 |
| Limite de 30 | 30 → 60 | 30 → 60 |
| Livre | 60 → 60 | 60 → 60 |

A transição de volta a Livre na .15 incluiu uma leitura mista de 38,5 reais e 60,3 envios/s. Nenhum extra foi gerado nas leituras estáveis de menu. O teste injeta o mesmo sinal de suspensão da camada. A interface real do Steam e o filtro FSR do Gamescope não estavam presentes. Os 16 testes do controlador de escala com ambiente simulado abrangem ativação, desativação, foco, filtro manual, pressão e retomada. Não há medição do custo do upscale nesta comparação.

## Qualidade de imagem

[Erros absolutos por região](validacao/qualidade-60-v15.csv) em 640×360, relógio 6×, pares de entrada com pixels idênticos entre versões. Com uma previsão a cada dois reais e uma cena de 36 quadros, os dois primeiros ensaios a 40 selecionaram paridades opostas. Nenhum par móvel coincidiu. Para corrigir esse viés, acrescentei um quadro parado depois do corte apenas na cena de teste a 40, alternando a paridade a cada volta. A janela de 30 usa o ciclo original. O comparador rejeita pares repetidos ou sem correspondência. A referência analítica avança meio passo do movimento, 16,67 ms a 30 e 12,5 ms a 40. Ela não avalia a posição ideal em cada variação do prazo.

| Teto | Região | Erro médio por canal .14 → .15 | Pior média de um par .14 → .15 |
|---|---|---:|---:|
| 30 | Fios | 0,7196 → 0,7144 | 1,0528 → 1,0556 |
| 30 | Contorno | 1,8674 → 1,8465 | 2,6098 → 2,5720 |
| 30 | Fundo revelado | 4,7053 → 4,6909 | 6,2348 → 6,1856 |
| 40 | Fios | 0,7167 → 0,7169 | 1,3139 → 1,3056 |
| 40 | Contorno | 1,8311 → 1,8380 | 2,5890 → 2,6004 |
| 40 | Fundo revelado | 4,6949 → 4,7019 | 6,3333 → 6,3674 |

Cada teto usa 20 pares móveis e um corte por execução. Comparei três capturas finais da .15 com o mesmo conjunto de controle da .14 para cada teto. As três deram os mesmos resultados a quatro casas decimais. O traço fixo e o corte tiveram erro zero. A pior alta no máximo de contorno ou fundo foi de 0,54% no fundo a 40. Todos ficaram dentro dos 5% usados como tolerância no projeto. A cena não comprova qualidade no Trails, em FSR, com pressão persistente ou nos intervalos desiguais em que há ajuste de fase.

**Alteração rejeitada.** Quando a compensação de atraso do relógio também mudava o avanço de movimento a 30 reais, o erro no pior contorno subiu de 2,6098 para 2,9413 no primeiro par de ensaios. Em outras duas passagens, passou de 2,8163 para 2,9811 e de 2,5852 para 2,6932. A 40 sem confirmação também houve uma passagem de 2,5890 para 2,9867. Na versão final, três intervalos dentro de ±0,75 ms do alvo preservam o meio passo a 30 e a 40 sem fase conhecida. A 40 com fase conhecida o agendador ainda considera as duas partes desiguais dos 50 ms. O replay de cadência produziu as mesmas 96 linhas antes e depois da correção de movimento.

## Verificações de regressão e atualização

- Unidades C++ das duas versões aprovadas. Os ensaios anteriores sem limite individual produziram os mesmos resultados nas 588 condições de cadência, 48 de pressão, 15 de recuperação e 840 linhas dos modos normal, detalhado, janelas e estresse do replay. Foram 1.491 linhas de controle por versão, incluindo variações do mesmo teste.
- No Linux passaram 87 testes Python do plugin e 10 da camada na .14, 90 do plugin e 11 da camada na .15. No painel da candidata passaram 25 testes Node, a checagem TypeScript e o build. O ensaio instalado a 44 FPS alternou previsão, interpolação e previsão, desativou a camada e conferiu o teto manual.
- Os dois leitores, o da .14 e o do ZIP do receptor, aceitaram os resumos de quatro grupos de 46 janelas de produção pelo formato existente. O teste usou amostras sintéticas, sem parear equipamentos ou enviar dados pela rede local.
- Empacotamento repetido com SHA-256 idênticos. O ZIP do plugin e o portátil incluem a mesma biblioteca ELF de produção, sem relógio de teste ou captura de imagens. Na execução a partir do ZIP foram 30 reais, 60,01 úteis/s e quatro de quatro janelas a 480×270 no limite de 30. O atualizador da .14 reconheceu a versão, o nome do arquivo, a URL esperada e o digest real em uma resposta simulada. Instalação, atualização, retorno à .14 e nova atualização em um diretório pessoal descartável conservaram perfis de 30 e 40, escolhas diferentes de upscale e preferências DXVK e VKD3D. A confirmação ao vivo no Decky depende de uma publicação autorizada.

## Como repetir

Use a [compilação do projeto](README.md) para cada revisão e o mesmo código de medição da .15 nas duas. Aponte `REV` para a árvore de fontes que se deseja medir. Use uma pasta diferente para cada saída. Em cada teste de produção extraia a cena e a biblioteca correspondentes. Para o controle, use a cópia de `medir.py` da .15 com a biblioteca da .14.

```sh
c++ -std=c++20 -O2 -I"$REV/layer/src" bench/fixed.cpp -o "$TMPDIR/fixed"
"$TMPDIR/fixed"
python3 bench/switch.py v14 v15
python3 v15/medir.py --limite 30 --size 1152x720 --segundos 16
python3 v15/medir.py --limite 40 --size 1152x720 --segundos 16
for cap in 30 40
do
  python3 "$REV/layer/tests/run.py" "$REV/build/test" --x11 --time-scale 3 --only "deck-cap-$cap" --keep "traces-$VERSION"
done
python3 bench/summarize_fixed.py trace 14:A:traces-14 15:A:traces-15
python3 bench/summarize_fixed.py production "14:$JSON14" "15:$JSON15"
```

Para compilar o replay, defina `TMPDIR` como diretório temporário gravável. Em `--keep`, defina `VERSION` como 14 ou 15. Para o teste a 1152×720, a .15 aceita `--cap-size 1152x720`. Na .14 alterei apenas o argumento `--size` da cena de 480×270 para 1152×720 em uma cópia temporária do executor. Defina `JSON14` e `JSON15` com os caminhos dos arquivos. Passe a `production` cada nome de JSON precedido pela revisão na ordem em que rodou. Nos casos de validação use `--time-scale 2 --validation DIRETORIO`. A análise de imagem usa `bench/reference.py --prepare` com a opção `--odd-cycle` apenas a 40, cena instrumentada em vez do executável normal, `ZEROFG_DUMP_PAIR=1` e `--score` de um diretório com `--match` do outro, nos dois sentidos.

## O que falta confirmar no Deck

1. SteamOS, Gamescope e painel a 60 Hz, saída 1280×800 e jogo 1152×720. Desligar limites do Steam e do jogo. Ativar 60 FPS dinâmicos e Real primeiro. Repetir a mesma rota e câmera em ordem .14, .15, .15, .14, em condições térmicas comparáveis, com os tetos de 30 e 40. Separar pelo menos 60 s após o aquecimento em cada etapa. Repetir com o upscale automático desligado e ligado e verificar qual filtro ficou ativo. Incluir menu real, transições e área pesada. Conferir DXVK e VKD3D-Proton separadamente.
2. No diagnóstico local do Trails comparar reais, `planned`, `attempted`, `sent`, `repeats`, `lost_history`, `lost_image`, `lost_queue`, `lost_driver`, `gpu_reals` e tempo em pausa. Poucas decisões apontam para o ritmo de chegada ou pausa. Muitas perdas na aquisição pedem análise da swapchain. Conferir `generation_p95_ms`, `completion_p95_ms`, `return_p95_ms` e `phase_locked` antes de atribuir o problema à GPU. Medir custo do FSR, CPU, memória e energia no aparelho.
3. Comparar a sequência entregue com uma captura externa de movimento ou rastros de composição que identifiquem a imagem exibida. Medir o botão e a tela juntos a 240 quadros/s ou mais, pelo menos 50 ações por condição, e divulgar mediana e p95. A meta de menos de 80 ms continua em aberto. Conferir ainda textos, cabelo, partículas, inversões e cortes de câmera.

---

# ZeroFG .14 · Steam Deck a 60 Hz

**O que foi verificado.** Os jogos e o monitor dos testes são sintéticos. `real_fps` conta os quadros do jogo. `shown_fps` conta os envios ao driver, que podem incluir previsões. O compositor pode descartar um envio. O teste não mede fótons, o botão físico nem o tempo de resposta da tela. As taxas observadas no Trails motivaram os testes, mas não há um traço dos tempos de quadro dessa partida.

## Limite do jogo e saída dinâmica

O valor `deck_real_cap` só pode ser salvo em perfil individual. Vale 0 (Livre), 30 ou 40. O campo `fps_cap` da configuração manual permanece independente. O teto da .14 controla o retorno à próxima iteração do jogo, depois do encaminhamento do quadro real. O dispositivo continua com alvo de 60 Hz e a tarefa da previsão pode enviar seu quadro durante a espera. O intervalo até o próximo prazo é recalculado quando se troca o teto. Um jogo mais lento não precisa aguardar o prazo vencido.

[Ensaio com a biblioteca de produção](validacao/limite-60-v14.csv) em Linux. No mesmo processo, a fonte de 90 FPS passou por Livre, teto de 40, menu, retomada, teto de 30 e Livre. Houve outro teste com uma fonte de 30 FPS. A tabela mostra medianas de janelas de aproximadamente um segundo marcadas como estáveis, depois de dois segundos em cada etapa. O arquivo inclui o aquecimento, as transições e as leituras sem arredondar para FPS inteiros.

| Etapa | Reais por segundo | Envios por segundo |
|---|---:|---:|
| Livre | 60 | 60 |
| 40 FPS | 40 | 60 |
| Menu Steam com teto de 40 | 40 | 40 |
| Retomada com teto de 40 | 40 | 60 |
| 30 FPS | 30 | 60 |
| Volta a Livre | 60 | 60 |
| Fonte de 30 com teto de 40 | 30 | 60 |

Na primeira janela que misturou jogo e menu, o contador ainda marcou 40 → 57,6. As três seguintes marcaram 40 → 40. As quatro conservaram 40 → 60 como a leitura anterior. Ao retirar o teto de 30, uma janela chegou a 63,2 → 65,2 antes de estabilizar em 60 → 60. A tela de 60 Hz não exibe todas essas submissões.

Durante a pausa no menu, o painel mostra a última leitura completa da partida se ela tiver até 1,5 s na entrada do menu. O aviso de proximidade do alvo só aparece com taxa real arredondada de pelo menos 59 para a meta de 60. O contador `layer_p95_ms` inclui a espera intencional do limitador. O contador `submit_p95_ms` mede até o envio do real. Nenhum deles determina o atraso do botão à tela.

## Intervalos curtos e longos

Uma mesma média de 40 FPS pode vir de intervalos de 25 ms, de um e dois ciclos de 60 Hz ou de pares como 13 e 37 ms. Na .13, 13 ms era um intervalo curto demais para prever o movimento e 37 ms podia ser considerado uma travada. O jogo podia ficar sem extras. Em 45 FPS com um intervalo duplo a cada três, o critério de início também podia deixar a geração inativa.

A .14 procura uma sequência repetida de um e dois ciclos. Confere o desvio acumulado em oito intervalos e só usa a repetição se ela contém os dois comprimentos. Para o caso fora dessa grade, exige 40 transições alternadas consecutivas, quatro pares recentes consistentes, retorno do driver em até 4,5 ms e folga na fila. A previsão parte do intervalo curto e continua limitada a metade dele. Oscilações isoladas não ativam essa exceção.

[Ensaio Vulkan com depuração](validacao/linux-60-v14.csv) em Linux, Xvfb e lavapipe com relógio simulado em 2× e validação de sincronização. As colunas `trace_*` agregam cinco segundos a partir de 2,004 s, ou três segundos no controle de 44 FPS. As colunas de estado e cadência usam a última janela de aproximadamente um segundo. A linha `trails-switch` usa taxas de entrada de 38, 40, 38, 44, 40 e 38 FPS com variação de tempo entre quadros. É uma simulação.

| Cenário de entrada | Envios/s .13 | Envios/s .14 | Intervalos acima de 25 ms .13 → .14 |
|---|---:|---:|---:|
| 40 FPS com 13 e 37 ms alternados | 40,0 | 60,0 | 100 → 100 |
| 38 FPS em ciclos inteiros | 59,0 | 59,8 | 82 → 41 |
| 40 FPS em ciclos inteiros | 58,8 | 59,8 | 99 → 32 |
| 45 FPS em ciclos inteiros | 45,0 | 59,8 | 75 → 31 |
| 44 FPS regulares | 60,0 | 59,67 | 0 → 0 |
| Variação de 38 a 44 FPS | 59,8 | 60,0 | 68 → 72 |
| Teto de 30 FPS | Indisponível | 60,0 | 0 na .14 |
| Teto de 40 FPS | Indisponível | 59,8 | 33 na .14 |

Os oito casos da .14 passaram, com 2.776 reais e 1.360 pares de previsão sem erros de ordem ou validação. A rodada de depuração usou a compilação anterior ao ajuste final que mantém o teto na pausa do menu. Os oito casos rodam sem abrir o menu. O teste de produção acima usa a correção final.

Em 13/37 ms, os intervalos maiores que 33 ms passaram de 100 para zero. Os maiores que 25 ms continuaram em 100 porque a previsão sai cedo para limitar a extrapolação de movimento. Outra execução da correção sem teto registrou 59,4 envios/s. A média próxima de 60 não significa intervalos uniformes de 16,67 ms. O caso variável teve quatro intervalos longos a mais. Diferenças pequenas em janelas curtas podem refletir variação do teste.

## Simulação reproduzível do agendador

[Resultados completos](validacao/cadencia-60-v14.csv) com [o mesmo programa](bench/cadence.cpp) compilado contra os dois cabeçalhos. São 588 condições por versão, 200 entradas para aquecer e 2.400 medidas por condição. O gerador pseudoaleatório usa semente fixa. O modelo representa uma fila ordenada com corte de 3,5 ms, custo de GPU de 5 ou 12 ms, com ou sem confirmação do real. O atraso artificial em cada chegada varia de zero ao valor em `jitter_us`. O teste injeta os tempos de entrada diretamente, sem o limitador.

- Em 108 casos de 38 a 46 FPS alinhados a ciclos inteiros (`ticks`), a média passou de 57,74 para 60,00 envios/s. Com intervalos regulares (`even`), permaneceu em 59,98.
- A 38 FPS, alternando intervalos a partir de 13,5 ms (`boundary`) com até 1,1 ms de variação, o resultado passou de 42,20 para 57 envios/s. Há um intervalo longo a cada dois reais. Usá-lo só uma vez dá 19 extras por segundo. Forçar mais extras nesse padrão pode atrasar o próximo real.
- No padrão `mixed`, o ritmo muda a cada 85 reais. A média caiu ligeiramente de 59,04 para 58,89 e a média dos p95 simulados da chegada do real até o ciclo de exibição passou de 33,22 para 32,84 ms. A coluna `extra_before_short` só é avaliada em `ticks`, `mixed` e `drift`. O modelo não prevê o desempenho da GPU do Steam Deck.

A partir da raiz da .14, com o histórico da .13 disponível e um compilador C++20, os comandos abaixo criam uma pasta temporária para o ensaio.

```sh
tmp=$(mktemp -d)
mkdir "$tmp/prev"
git show v0.6.0-deck.13:layer/src/deck_pacer.h > "$tmp/prev/deck_pacer.h"
c++ -O2 -std=c++20 -I"$tmp/prev" bench/cadence.cpp -o "$tmp/v13"
c++ -O2 -std=c++20 -Ilayer/src bench/cadence.cpp -o "$tmp/v14"
"$tmp/v13"
"$tmp/v14"
```

Os CSVs de cada execução têm as mesmas colunas após retirar a coluna inicial de versão. Para repetir os casos Vulkan, siga a [compilação do projeto](README.md) e execute individualmente os cenários com `--only`.

```sh
for caso in deck-cap-30 deck-cap-40 deck-alternate-40 deck-ticks-38 deck-ticks-40 deck-ticks-45 deck-44-lcd
do
  xvfb-run -a python3 layer/tests/run.py build/test --x11 --time-scale 2 --only "$caso" --validation /usr/share/vulkan/explicit_layer.d
done
```

O validador verifica ordem, sincronização e integridade. Para cobrar também os limites de desempenho do roteiro, repita sem `--validation`.

## Verificações e limites

- Passaram as unidades C++, 87 testes Python do projeto, 10 da camada, a verificação TypeScript e 24 testes Node. Os 48 casos de pressão e os 15 de recuperação conservaram as saídas da [versão .13](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.13/VALIDACAO.md).
- A instalação simulada em Linux verificou atualização, reversão e persistência de perfis. A interface foi conferida em prévia local estreita. O teste do atualizador usa o código da .13 e simula a confirmação do Decky. O protocolo do receptor não mudou.
- No aparelho, compare **Livre**, **40 FPS** e **30 FPS** no mesmo percurso do Trails em 1152×720, a 60 Hz, sem o limitador do Steam, com o mesmo TDP, perfil de fila e upscale. Aqueça 30 segundos e meça dois minutos por etapa com o menu fechado. Confira os dois números em **Mostrar FPS no jogo → Detalhes**. Repita na ordem inversa.
- Para conferir a meta de menos de 80 ms, filme botão e tela juntos a 240 quadros/s ou mais e compare mediana e p95 de pelo menos 50 ações por condição. Os extras não recebem uma nova leitura dos controles. A 30 FPS reais, o intervalo de simulação é de cerca de 33,3 ms, contra 25 ms a 40 FPS.

---

# Histórico da .13 no Steam Deck a 60 Hz

**Versão experimental para teste.** O [plano da .13](PLANO-0.6.0-deck.13.md) definiu metas para jogos compatíveis. A geração usa no máximo um extra por real. Com 26 reais o teto é 52 envios/s. A 30 reais o jogo ainda produz um quadro a cada 33,33 ms. Os extras não leem o controle de novo. Sem filmar o botão e a tela no aparelho, não é possível afirmar que a latência fica abaixo de 80 ms.

## O que mudou em relação à [.12](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.12/VALIDACAO.md)

- **Ritmo.** Em uma queda rápida, o agendador conserva a fase confirmada se os oito intervalos ainda forem válidos. Na primeira mudança evita alinhar o extra pelo ritmo antigo e limita a expansão da previsão. O segundo intervalo confirma a mudança. Mantém o estimador de tendência nas rampas e o caminho conservador sem confirmação. Continua descartando previsões vencidas antes de reservar a imagem.
- **Recuperação.** Duas amostras em três entre 16 e menos de 19,5 ms de GPU permitem preparar uma grade menor em segundo plano. A troca exige compatibilidade, previsão disponível e término do trabalho anterior. Após três excessos leves com folga para o próximo real, a primeira tentativa de retomar exige dois a quatro reais a um ritmo seguro. A tentativa tem intervalo mínimo de três segundos. Se falhar logo, cumpre o saldo da pausa original. Falhas de fila, driver e GPU severa mantêm os recuos de segurança.
- **Busca de movimento.** O motor usa timestamps concluídos para reconhecer pressão e compara o custo recente depois do real com o prazo disponível. Não soma o tempo de GPU duas vezes. Em pares estáveis sob pressão, pode pedir dois passos perto de 33–39 reais. O motor verifica a continuidade. Em pares espaçados usa no mínimo três passos com o movimento grosseiro do próprio par, somente com histórico suficiente. O primeiro par e os caminhos sem os requisitos mantêm a busca completa. A .13 distingue pedido e limite realmente gravado nos comandos. Esse limite não comprova quantas iterações cada bloco executou no shader.
- **Upscale.** O FSR automático tolera um incidente curto de fila ou imagem se já estiver sob controle do plugin. Continua cedendo à escolha manual. O aprendizado vale para a sessão da cadeia de imagens. Não há gravação de perfis aprendidos nem troca automática de TDP ou resolução em jogo.
- **Medição.** Um histograma fixo de 250 µs acompanha os intervalos entre envios úteis. Acima de 128 ms, o último grupo usa o máximo da janela. Pausas superiores a um segundo reiniciam essa medição, e o histórico de movimento continua expirando antes. As janelas com menu são excluídas. A [documentação do receptor](receiver/LEIA-ME.md) explica os limites da amostragem e do formato 4. As confirmações dos reais não medem a taxa de exibição dos extras.

## Agendador a 60 Hz

Comparação determinística, sem renderização. Cada linha combina seis configurações e 16 fases de tela por configuração. Cada fase usa 1.800 reais, com 300 de aquecimento. Percentual calculado pela soma dos segundos completos com 59 a 61 envios, dividida pela soma dos segundos completos. Vazios são intervalos simulados de 60 Hz sem um envio novo. Não há cópias por erro nesse modelo.

| Cenário | Janelas .12 | Janelas .13 | Vazios .12 | Vazios .13 |
|---|---:|---:|---:|---:|
| 30 fixos, carga normal, com confirmações | 100% | 100% | 0 | 0 |
| 30 fixos, estresse, com confirmações | 99,91% | 99,91% | 24 | 24 |
| Patamares, carga normal, com confirmações | 96,76% | 99,05% | 543 | 357 |
| Patamares, estresse, com confirmações | 74,04% | 95,66% | 3.141 | 1.001 |
| Rampa, estresse, com confirmações | 98,07% | 98,10% | 384 | 384 |
| Patamares, estresse, sem confirmações | 81,76% | 81,76% | 1.912 | 1.912 |
| Patamares inéditos, confirmações intermitentes | 88,55% | 91,21% | 1.795 | 1.504 |
| Rampa inédita, confirmações intermitentes | 92,62% | 92,62% | 1.225 | 1.227 |

No estresse por patamares com confirmação, a média das seis taxas de lacunas acima de 25 ms caiu de 224,43 para 193,21 por minuto, queda de **13,9%**, aquém dos 25% propostos. Acima de 33,3 ms, passou de 12,25 para 5,79 por minuto. A camada e o teste de recuperação usam o corte de 33,333333 ms. A meta de 95% ainda falha nos patamares sem confirmação e em sequências inéditas com confirmações intermitentes. Não houve retenção deliberada de reais nos replays. Isso não exclui atrasos do driver.

A média dos p95 entre entrada do real na camada e exibição simulada caiu de 29,761 para 25,242 ms nesse estresse. Em carga normal por patamares com confirmação subiu de 22,624 para 23,308 ms. A maior piora individual foi de 2,168 ms em estresse. Esse indicador começa depois da simulação do jogo. O deslocamento opcional do extra em até 1 ms ficou desligado porque, no mesmo estresse, manteve 1.001 vazios e aumentou o desvio quadrático médio dos intervalos de 4,287 para 4,338 ms.

Consulte [janelas completas](validacao/windows-60-v13.csv), [cenários regulares](validacao/replay-60-v13.csv), [estresse](validacao/stress-60-v13.csv) e [variantes isoladas de fase](validacao/phase-60-v13.csv). Em `windows`, use `input=-2` para patamares, `0` para rampa e `-1` para oscilação. `holdout=1` altera os patamares, a variação temporal e os cortes do compositor. Com `feedback=1`, interrompe as confirmações em 49 de cada 170 reais.

## Pressão, falhas e recuperação

[Quinze pares de cenários simulados](validacao/recovery-60-v13.csv) com dois segundos de aquecimento e oito medidos, sem confirmação do compositor. Os custos de cada grade e o tempo de construção são hipóteses explícitas. Nenhum ganho é atribuído à busca curta. Após a volta da carga normal, o teste mede o primeiro extra e três janelas consecutivas de 250 ms com ao menos 14 envios úteis por janela. Na camada em execução o relógio de recuperação começa ao sair da pausa porque o custo da cena durante a pausa é desconhecido.

| Cenário | Envios úteis .12 → .13 | Pausa em ms | Recuperação em ms |
|---|---:|---:|---:|
| 8 → 18 → 8 ms, quatro reais de pico, construção de 20 ms | 449 → 478 | 1.000 → 33 | 1.750 → 750 |
| Mesmo pico, construção de 120 ms | 449 → 477 | 1.000 → 33 | 1.750 → 1.000 |
| Um segundo de pico, sem ganho na grade menor | 449 → 452 | 1.000 → 833 | 1.000 → 1.000 |
| 20 ms contínuos, sem ganho | 255 → 255 | 7.366 → 7.366 | Sem alívio da carga |
| Bloqueio no driver | 444 → 444 | 966 → 966 | 1.000 → 1.000 |
| 59 → 30 → 26 → 30 → 59 | 458 → 458 | 0 → 0 | 750 → 750 |

No primeiro caso o primeiro extra passou de 1.016 para 50 ms após a normalização e as lacunas acima de 25 ms de 31 para 2. Em nenhum dos 15 cenários houve menos envios úteis, mais lacunas ou mais tempo em pausa. Falta de memória e recusa da grade menor foram simuladas separadamente. `-1` nos campos de retorno indica que não houve recuperação observável até o fim. A simulação não reproduz o custo real de duas grades na GPU do Deck.

Para repetir, compile `bench/replay.cpp` e `bench/pressure.cpp` com C++20 e `-Ilayer/src`, uma vez com `-DZFGL_DECK12_PACING` e outra sem a definição. Use `--windows`, `--stress` ou nenhum argumento no replay, e `--recovery` no teste de pressão. A compilação de controle reproduziu as 600 linhas de agendamento da .12 e os 48 casos originais de pressão. Para reverter o plugin no aparelho, use o [ZIP da .12](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.12/Decky-ZeroFG-VK-v0.6.0-deck.12.zip) com o jogo fechado.

## Linux e Vulkan

As bibliotecas e a cena da .12 foram recompiladas com os mesmos hashes da publicação de controle. Para a .13, a cena de produção mantém o hash anterior. Os três pacotes foram gerados duas vezes com resultados idênticos. Os dois ZIPs destinados ao Deck carregam a mesma biblioteca x86-64 de produção, SHA-256 `df43bcd37ea1578e0063ba0b2fd055287740a6cf96a124df7bdbad02e72b5710`. A versão de depuração inclui recursos de teste que o empacotador rejeita.

[Quatro passagens pelo teste portátil](validacao/portatil-60-v13.csv) em Debian 13 virtualizado, Xvfb e lavapipe por software. Cada passagem usou `python3 medir.py --variar --size 480x270 --segundos 36`. As duas primeiras amostras de cada passagem estão no arquivo e foram excluídas do cálculo. A comparação entre versões usa a taxa original de envios ao driver. A .13 também permite excluir cópias por erro e conferir os intervalos.

| Ordem | Versão | Média de reais/s | Janelas de 59 a 61 envios/s | Mínimo de envios/s | Mediana do p95 para enviar o real | Mediana do p95 da camada |
|---:|---|---:|---:|---:|---:|---:|
| 1 | .12 | 42,055 | 32/33 | 58,5 | 0,15 ms | 0,45 ms |
| 2 | .13 | 42,052 | 33/33 | 59,0 | 0,15 ms | 0,41 ms |
| 3 | .13 | 42,045 | 32/33 | 58,6 | 0,15 ms | 0,43 ms |
| 4 | .12 | 42,042 | 32/33 | 58,7 | 0,14 ms | 0,39 ms |

A mediana de envios foi 60 nas quatro passagens. A diferença de uma janela entre versões é pequena demais para atribuir ganho à mudança. As 66 janelas válidas da .13 também passaram pelo leitor do formato 4. Foram 3.997 envios úteis em 66,704 s, média de **59,92/s**, com 65/66 janelas na faixa, 241 lacunas acima de 25 ms e nenhuma acima de 33,33 ms. Houve 1.198 decisões de extra, com 1.193 envios, três descartes por histórico, dois intencionais e zero repetições. Dos 1.193, o motor gravou 438 limites de dois passos, 498 de três e 257 de quatro. O FSR real do Gamescope e a APU do Deck ficam fora deste ensaio.

### Movimento e contornos

[Comparação com referência analítica](validacao/quality-60-v13.csv) a 640×360 com `bench/reference.py`, cena instrumentada apenas para o teste, relógio de teste em 8× e pares de entrada iguais nas duas versões. Em 21 pares o traço fixo teve erro zero. No corte de referência o erro foi zero. Nos 20 pares móveis o pior erro absoluto médio por par aumentou de 2,5701 para 2,6098 no contorno, de 6,2348 para 6,3523 no fundo revelado e de 1,0556 para 1,0750 nos fios. Contorno e fundo ficaram dentro da tolerância de 5%. A verificação de inversão passou nas duas versões. A cena é pequena e não representa todas as câmeras, partículas e interfaces dos jogos.

### Entrada fixa a 30 FPS

Na [passagem isolada da .13](validacao/fixo-30-v13.csv), com `--fps 30 --size 480x270 --segundos 55`, as 51 janelas após as duas iniciais ficaram entre 59 e 61 envios úteis/s. Foram 1.557 reais e 1.557 previsões em 51,889 s somados pelas janelas, cerca de 60,01 envios/s com arredondamento. Nenhum intervalo acima de 25 ms. O maior mediu 17,433 ms. A meta de 98% foi atendida nesta cena com margem. Não houve teste equivalente no Trails ou em 1152×720 com FSR no aparelho.

### Camada de depuração

Nos [nove cenários Linux](validacao/linux-60-v13.csv), 3.122 reais em ordem e 1.828 pares de previsão, sem envio da previsão antes do real, divergência no prazo calculado ou erro de validação. O relógio simulado foi ajustado para 2×. As colunas de cadência descrevem a última janela de cada cenário. Os intervalos do traço excluem os primeiros 90. A execução com variação terminou em 40,9 → 59,9 na última janela, com cobertura completa no monitor simulado. As unidades C++ também passaram. Com sincronização e Khronos Validation 1.4.372 em lavapipe, passaram os casos de pico a 30 FPS com identificadores de apresentação, recuperação a 44 FPS, aquisição, HUD e superfície de 10 bits. A versão 1.4.309 do validador havia parado na espera final por um identificador de apresentação depois de 210 reais. A repetição com o validador atualizado concluiu os 210 reais sem esse bloqueio. Não foi determinada a causa da diferença entre validadores.

## Atualização, reversão e o que falta testar

O painel passou na verificação TypeScript e nos 21 testes Node. A instalação com o backend do Decky simulado em Linux como usuário comum preservou dois perfis, as opções de DXVK e VKD3D e o upscale ao atualizar, voltar à .12 e reinstalar a .13. A coleta continuou desligada. O teste de rede local verificou a negociação entre as quatro versões do protocolo e a confirmação de recebimento. No teste de menu com o sinal de foco simulado, a camada passou de 60 envios para 30 reais sem previsões e voltou à geração depois de expirar o sinal. O teste do atualizador valida o pedido de confirmação. A instalação real pelo Decky precisa ser confirmada no aparelho.

No Deck a 60 Hz, comece pelo mesmo percurso no Trails em 1152×720 com FSR confirmado. Compare nativo e duas passagens por versão na ordem .12, .13, .13, .12. Mantenha a potência e a fila iguais, aqueça 30 s e meça 120 s por passagem. Repita em 1280×800. Só experimente 1024×640 se o jogo aceitar e você quiser testar a redução com reinício. Separe os trechos abaixo de 30, as mudanças de área, as travadas e o retorno do menu.

Ainda faltam testes em aparelho com três caminhos gráficos, DXVK, VKD3D-Proton e Vulkan nativo, além de energia, temperatura e pior minuto de uma partida de 15 minutos. Para o limite de 80 ms, filme botão e tela juntos a 240 quadros/s ou mais e compare a mediana e o p95 de pelo menos 50 ações por condição. As medições internas não incluem a leitura do botão, toda a simulação do jogo e a resposta do painel.
