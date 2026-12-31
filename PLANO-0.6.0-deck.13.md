# ZeroFG .13 · 60 FPS mais consistentes no Steam Deck a 60 Hz

Plano de trabalho de 31/12/2026 para a [base .12](https://github.com/lucascaetano/Decky-ZeroFG-VK/tree/00b7cfebc593ae3127a2791f9a046dbd64cbae7e). As metas abaixo são os critérios definidos antes da implementação. A [validação da .13](VALIDACAO.md) registra os resultados, as limitações e o que depende do aparelho.

**Primeiro, reduzir o tempo que o jogo passa sem geração após um pico de GPU. Depois, melhorar a distribuição dos extras quando o jogo muda de ritmo.** Manter Real primeiro, alvo dinâmico de 60, upscale automático opcional e as preferências por jogo. Não impor limite de 30 FPS nem atrasar um real para encaixar uma previsão.

## Resumo das prioridades

| Ordem | Entrega | Por que vem nessa posição |
|---|---|---|
| 1 | Medir as perdas por causa, sem mudar o comportamento | Permite comparar versões e evita tratar fila cheia como GPU lenta. |
| 2 | Reduzir o tempo de recuperação após um pico | Ataca a queda mais severa observada, perto de 30 reais. |
| 3 | Corrigir a distribuição dos extras nas mudanças bruscas | Pode melhorar a fluidez mesmo quando o contador já marca 60. |
| 4 | Ajustar busca e upscale por gargalo | Amplia a cobertura depois de comprovar a segurança das etapas anteriores. |

A unidade de referência é uma atualização a cada 16,67 ms. Neste plano, um envio útil é um real ou uma geração concluída, excluindo cópias de recuperação por erro. Esse indicador não comprova que houve movimento novo ou que a tela exibiu a imagem.

## O que limita a .12

| Evidência | O que vale testar |
|---|---|
| No [portátil em Linux virtualizado](validacao/portatil-60-v12.csv), 31 das 33 janelas após aquecimento ficaram entre 59 e 61 envios/s. A mediana foi 60, a média das janelas 58,97 e o mínimo 30. | Medir também a pior sequência e o tempo de recuperação. Uma mediana de 60 esconde uma queda perceptível. |
| Com a entrada em 30 FPS, a janela 14 marcou pressão de GPU e p95 de geração de 18,56 ms. A 15 caiu para 30 envios/s e já indicava grade reduzida. A 16 chegou a 59,1 com p95 de 13,45 ms. | Separar o tempo da pausa de segurança, o da preparação da grade e o da retomada. Os registros atuais não isolam qual causou a queda. |
| No [estresse por patamares](validacao/stress-60-v8.csv), houve 3.141 atualizações simuladas sem novo envio com confirmação de tela e 1.912 sem ela. No teste de rampa foram 384 e 563, respectivamente. | Reduzir a influência das confirmações antigas após um salto. Manter o benefício nas rampas suaves. |
| Entre 33 e menos de 40 FPS reais, 153 de 211 previsões avaliadas terminaram após o prazo interno. Nesse grupo houve 153 pares atrasados observados e zero esperas seguintes de aquisição de pelo menos 2 ms. | Usar o custo para escolher a qualidade. Um atraso interno isolado não basta para cancelar o próximo extra. |
| Na [simulação de pressão](validacao/pressure-60-v11.csv), a 30 reais com 12 ms de geração, a saída caiu de 59,85 para 55,88 envios/s ao introduzir bloqueios do driver. | Tratar gargalos de apresentação e GPU de formas diferentes. |

As janelas do portátil duram aproximadamente um segundo, a 480×270 em lavapipe. Os dois primeiros registros foram excluídos do cálculo principal e devem continuar disponíveis para avaliar a partida a frio. Os replays e a simulação de pressão reproduziram os resultados anteriores com a .12, conforme a [validação](VALIDACAO.md). Para conferir o estresse, filtrar `version=deck.8`, `hz=60` e somar `empty_60hz` por `feedback` nas seis combinações de cada perfil. O campo `input=-2` indica patamares e `input=0` indica rampa. São testes de agendamento, sem medição da tela física.

## Como a .13 deve se comportar

| Jogo ou trecho | Decisão desejada |
|---|---|
| 60 reais ou mais | Seguir em modo nativo. Evitar iniciar o motor por uma travada isolada. |
| 50–59 reais | Gerar poucos extras, só quando houver espaço. Abandonar uma previsão vencida antes de reservar a imagem. Não acumular dívida para o quadro seguinte. |
| 40–49 reais | Distribuir os extras no relógio de 60 Hz. A 40, buscar cerca de 20 extras/s. A 45, cerca de 15. Validar o movimento mesmo quando o último par processado é antigo. |
| 33–39 reais | Ajustar o custo dos extras frequentes sem deixar um pico desligar a geração por segundos. A 36, buscar cerca de 24 extras/s. |
| 30–32 reais | Prioridade máxima para manter o ritmo de um real seguido por um extra quando necessário. Exigir folga para o próximo real. |
| Abaixo de 30 reais | Com um extra por real, 28 permitem até 56 e 25 até 50. Favorecer a recuperação do FPS real. Nunca contabilizar cópias por falha como movimento novo. |
| Travada, troca de cena, menu ou retorno do modo de suspensão | Invalidar o histórico que deixou de representar o jogo. Retomar com um par real válido e manter as proteções de foco e fila. |

A cobertura inicial é a dos [jogos compatíveis com a camada](README.md#compatibilidade-e-reversão), em Vulkan 64 bits, DXVK ou VKD3D-Proton, tela interna e SDR. Não há promessa universal de 60 FPS. Jogos com anti-cheat ficam fora dos testes.

## Ordem de implementação

### 1. Descobrir onde cada intervalo foi perdido

**Primeira entrega** em [swapchain.cpp](layer/src/swapchain.cpp), [deck_pacer.h](layer/src/deck_pacer.h), [metrics.py](py_modules/zerofg_vk/metrics.py) e [medir.py](bench/medir.py).

- Registrar por janela os extras planejados, tentativas, envios concluídos, repetições e perdas por causa. Separar falta de imagem, fila, driver, GPU, histórico inválido e pausa intencional. Distinguir um intervalo em que nenhum extra era necessário.
- Medir p95 e p99 dos intervalos entre envios, lacunas acima de 25 e 33,3 ms por minuto, maior sequência, tempo em pausa e tempo até recuperar a saída. Usar histograma fixo em memória, sem arquivos, alocações ou esperas adicionais por quadro.
- Medir separadamente a cadência dos envios e a cadência de exibição quando houver evidência independente suficiente. As confirmações dos reais não confirmam todos os sintéticos. Sem essa cobertura, indicar que a exibição é desconhecida.
- Registrar pedido e execução da busca. A .12 pode pedir três passos e executar quatro se a pirâmide não puder ser reutilizada. Registrar a decisão do motor na CPU e separar amostras válidas de GPU por grade e continuidade do par. Não ler dados da GPU de forma síncrona.
- Manter os dados locais e a coleta opcional por jogo. Preservar leitores anteriores por negociação de versão. Excluir o menu das métricas de partida e registrar o tempo excluído.

**Teste de saída** com a política nova apenas em observação. Os replays devem manter as decisões da .12. Cada previsão concluída ou descartada deve ter um destino contábil único. Investigar se a instrumentação acrescentar mais de 0,2 ms ao p95 da camada.

### 2. Evitar a queda longa quando a GPU encosta no limite

A .12 pode pausar após três excessos seguidos. O nível intermediário requer cinco amostras quentes. Perto de 30 estáveis a busca já pode usar dois passos, portanto passar de quatro para três não resolve esse caso.

1. Medir o tempo disponível depois do envio do real. Comparar com o custo recente de pares semelhantes e uma margem para acordar a thread. Usar o tempo total observado para estimar a conclusão e os timestamps da GPU para atribuir a causa. Não somar duas vezes a GPU.
2. Testar uma reação a dois sinais de pressão em três amostras válidas. Nos pares com quatro passos, tentar três. Nos pares contínuos já baratos, avaliar antecipar a preparação da grade menor. Com poucas amostras, manter a decisão da .12.
3. Preparar a grade menor em segundo plano apenas sob pressão sustentada, se houver memória. Verificar os recursos antes da troca. Se a construção falhar ou a nova grade não aceitar previsão, conservar o motor existente. Se a GPU já estiver saturada, priorizar o jogo e manter a proteção.
4. Em um excesso marginal com fila livre, comparar deixar passar apenas um extra com a pausa atual. Testar a retomada depois de dois a quatro reais saudáveis. Em bloqueio grave, perda de dispositivo ou falhas repetidas, manter o recuo de segurança. Restaurar qualidade devagar para evitar alternância constante.

**Teste de saída** em [pressure.cpp](bench/pressure.cpp). Adicionar carga variável de 8 → 18 → 8 ms, além de 20 ms sustentados, falta de memória e recusa do motor. O simulador precisa representar o custo de cada grade e o tempo de construção. Com custo fixo em 20 ms, nenhuma política de qualidade pode provar economia. Medir o ganho real na camada Vulkan.

### 3. Melhorar a cadência em mudanças rápidas

- Em `DeckPacer::Forecast`, comparar a regra atual com uma que confirme a mudança de patamar em dois intervalos. Durante a transição, limitar a correção baseada na fase antiga. Preservar o estimador de tendência nas rampas.
- Em `Schedule`, testar pequenos deslocamentos do horário **do extra** quando a fase da tela for confiável, começando por até 1 ms. Recalcular a fração de movimento para o instante escolhido. Respeitar a previsão de chegada do próximo real, a ordem da fila e o limite de um extra. Sem confirmação confiável, usar o caminho conservador.
- Em `Miss` e `Pause`, separar sequências por causa e manter uma proteção global contra falhas mistas persistentes. Uma imagem indisponível não prova que a GPU precisa de menos qualidade. Se o próximo real estiver bloqueado, aliviar a fila antes de pedir outro extra.

**Teste de saída** em [replay.cpp](bench/replay.cpp). Comparar cada alteração isolada e depois combinada. Variar o atraso do compositor, a confiança na fase e a presença de confirmações. Reservar sequências inéditas para validar a escolha final.

### 4. Ajustar o custo por tipo de jogo

- **GPU limitada.** Medir separadamente busca, preparação e composição. Testar dois passos em 33–39 somente em pares contínuos e estáveis. Em pares espaçados, experimentar três passos usando o movimento grosseiro do próprio par. Não reutilizar vetores antigos após cortes ou inversões. Conferir o [patch do motor](layer/patches/zerofg-deck-zruntime.patch).
- **CPU, limite interno ou gargalo desconhecido.** Comparar o mesmo trecho com e sem geração. Não reduzir resolução por padrão quando a GPU da camada está folgada. Se o jogo está limitado internamente em 30, manter o caminho 2×.
- **Driver ou compositor.** Identificar bloqueios no retorno e nas aquisições seguintes. Comparar as opções de fila disponíveis por API sem alterar opções de inicialização automaticamente.
- **Upscale.** Hoje [upscale.py](py_modules/zerofg_vk/upscale.py) pode retirar o FSR por 15 s após qualquer pressão. Testar preservá-lo em incidentes isolados de fila ou imagem. Manter recuo em sobrecarga persistente. Avaliar 1152×720 e depois 1024×640 com consentimento e reinício, somente se o jogo aceitar. Ampliar uma imagem nativa já renderizada não reduz o trabalho do jogo.
- **Adaptação por jogo.** Começar em memória na sessão atual. Só testar persistência após comprovar benefício. Revalidar por resolução, API, versão do plugin e perfil de potência. Descartar o aprendizado incompatível. O usuário mantém o controle das configurações.

## Critérios para liberar pelo Decky

Metas iniciais de engenharia, sujeitas a validação. A comparação deve passar por cenário, sem compensar piora em um jogo com melhora em outro.

| Medida | Meta proposta |
|---|---|
| 30 FPS sustentados com margem de GPU | Pelo menos 98% das janelas de 1 s entre 59 e 61 envios úteis, descontando repetições por erro. |
| Variações entre 30 e 59 | Pelo menos 95% das janelas na faixa e redução de 25% nas lacunas acima de 25 ms por minuto em cenários problemáticos. |
| Patamares no estresse com confirmação | Reduzir de 3.141 para no máximo 2.355 intervalos simulados vazios. Nas rampas com confirmação, manter no máximo 391 vazios. Nos patamares sem confirmação, no máximo 1.950. Ambos admitem até 2% de variação. |
| Retorno de um pico breve | Voltar a três janelas consecutivas e sem sobreposição de 250 ms com pelo menos 14 envios úteis, em até 1 s depois de a carga normalizar. Medir também o tempo até o primeiro extra. |
| Preservação do jogo | Perda máxima de 2% nos FPS reais frente à .12, sem aumento superior a 1 ms no p95 de entrega do real ao driver. Conferir também o jogo nativo. |
| Qualidade e estabilidade | Nenhum erro de ordem ou validação Vulkan, deriva no traço fixo ou rastro no corte de referência. Pior erro médio por par em contorno e fundo até 5% acima da .12. |
| Resposta dos controles | Medir mediana e p95 no Trails perto de 30 reais. Reservar a afirmação de menos de 80 ms para os cenários em que o p95 físico ficar abaixo desse valor. |

**Protocolo no aparelho.** Comparar nativo, .12 e candidata .13. Usar pelo menos três jogos, incluindo Trails via DXVK, um título via VKD3D-Proton e um Vulkan nativo. Incluir cenários leves e pesados, estáveis e com variação, sob o mesmo limite de potência e temperatura inicial comparável. Começar com 60 Hz, 1152×720 e FSR confirmado. Repetir em 1280×800 como controle quando suportado.

Fazer duas passagens por versão em ordem .12 → .13 → .13 → .12, com 30 s de aquecimento e 120 s medidos por passagem. Repetir se o resultado mudar de sinal ou ficar dentro da variação entre controles. Incluir 30 fixos, 40, 45, 50, 55–60, quedas 59 → 30 → 26 → 30 → 59, troca de área e retorno do menu. Reportar os trechos abaixo de 30 separadamente. Medir energia, temperatura e pior minuto de uma sessão de 15 minutos. Para latência, filmar botão e resposta da tela juntos a 240 quadros/s ou mais, com pelo menos 50 ações por condição.

**Decisão de lançamento.** Começar pela medição e pela recuperação de GPU. Habilitar cada mudança de política apenas quando superar os controles com as proteções acima. Manter o comportamento da .12 como recuo. Validar a atualização pelo Decky, preservação dos perfis, compatibilidade do receptor e reversão. Adiar geração 3×, alterações automáticas no TDP e troca forçada de resolução durante a partida.
