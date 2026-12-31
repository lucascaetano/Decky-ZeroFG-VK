# ZeroFG .15 · limites de 30 e 40 reais a 60 Hz

## Auditoria do controle

O controle é a tag `v0.6.0-deck.14`, commit `83dcea4`. O alvo é SteamOS com Gamescope a 60 Hz, 1280×800, jogo a 1152×720, ajuste automático de escala, Real primeiro e 60 FPS dinâmicos, limite do Steam desligado. O resumo local do receptor estava vazio. Não há traço da partida do Trails. Entre 38 e 44 reais, os 43–46 envios observados são compatíveis com vários problemas. Separar falta de decisão, imagem indisponível, bloqueio, GPU, aquecimento e descarte pelo compositor exige uma coleta real.

- A .8–.9 encurtou a espera na aquisição e antecipou o real. A .10 introduziu os relatórios. As .11–.13 separaram retorno do driver, GPU e custo até a fence, reduziram a busca e introduziram recuperação e contagem de envios úteis. A .14 reconheceu sequências de ciclos e adicionou o limitador por jogo. Os [ensaios da .14](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.14/VALIDACAO.md) registram 60 envios/s a 30 e 40, mas 33 lacunas acima de 25 ms no teste com teto de 40. Os testes Radeon antigos usam outro hardware.
- Em `Swapchain::Present`, o teto governa o retorno depois da apresentação. O agendador da .14 não recebe essa informação. Oito intervalos alimentam uma tendência. Um desvio de chegada pode consumir uma posição de saída ou induzir uma troca de ordem. Acima da média de 36,5 ms o real pode voltar a aguardar a interpolação. Na oscilação de 27–30 do novo replay, isso ocorreu em mais de oito mil quadros por conjunto de 16 fases.
- Com 40 reais uniformes, o intervalo é de 25 ms. Um extra por dois reais dá 12,5 / 12,5 / 25 ms nos envios, ainda que a tela consiga consumir um por ciclo. Em 13/37 a .14 reconhece o espaço mas usa 6,5 ms como prazo e horizonte. Sobram 30,5 ms até o próximo real. Na sequência de um e dois ciclos ocorre problema semelhante. O teto de 40 não garante que o jogo cumpra 25 ms.
- O modo de previsão envia o real antes da aquisição do extra. A cópia para o histórico exclui o HUD da camada. Dois trabalhos, três históricos e um semáforo por imagem protegem o reuso. A aquisição do extra já usa espera zero, há consulta de fence sem bloqueio e saída direta RGBA8 quando compatível. Remover uma cópia indiscriminadamente invalidaria o histórico após a entrega ao compositor. Cancelar uma imagem já adquirida exigiria devolução segura. A prioridade é decidir antes da aquisição.
- O trabalho de fluxo usa pirâmide e busca em duas direções. Em pares espaçados de 40 o resultado anterior não corresponde necessariamente ao par atual. A busca não pode presumir continuidade. Na composição, cada bloco de 8×8 enumera uma região de fluxo com divisão e resto por uma largura variável. É possível preservar o conjunto de amostras usando as coordenadas locais.
- O ensaio portátil antigo controla a taxa da cena, sem ativar o teto por jogo. O replay antigo injeta chegadas. Nenhum dos dois isola a interação do relógio de retorno com a escolha do extra.

## Referências e decisões

[Gamescope, processamento de commits](https://github.com/ValveSoftware/gamescope/blob/master/src/steamcompmgr.cpp#L8375-L8386) adia commits FIFO para o próximo vblank elegível da janela. Isso pode formar fila. Perder o prazo de composição e trocar uma imagem pronta por outra são hipóteses distintas. O teste simula FIFO e, separadamente, a substituição pelo envio mais recente. Nenhum dos modelos prova descarte no Deck. Uma confirmação de real ou o fim das operações da fila não prova a exibição do extra.

A [swapchain de frame generation da AMD](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/main/Kits/FidelityFX/docs/techniques/frame-interpolation-swap-chain.md) separa espera da GPU e apresentação. Manter os dois trabalhadores existentes evita esperar a fence com a fila bloqueada. As [notas recentes do SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/releases) restringem o novo pacing assistido a hardware e drivers específicos. Não depender dele no Deck. O [histórico do ZeroFG](https://github.com/ZeroFGLabs/ZeroFG/releases/tag/v1.0.2) discute a transição de ritmo e os quadros atrasados. O [DXVK](https://github.com/doitsujin/dxvk/blob/master/dxvk.conf) documenta limites próprios e controle da fila. Manter uma única autoridade de limite no ensaio. Pesquisa conceitual, sem importar código, modelos ou binários desses projetos. Mantidas as dependências e licenças do repositório.

## Plano por prioridade

| Ordem | Intervenção a testar | Ganho procurado | Risco e critério de latência |
|---|---|---|---|
| 1 | Relógio 2× condicionado à cadência real e ao teto de 30 | Evitar lacunas e interpolação com retenção nas quedas leves | Não prever sobre travada, preservar pausa de segurança |
| 2 | Razão 3/2 condicionada ao ritmo, prazos separados do avanço de movimento | Melhorar piores intervalos em 40, ciclos e 13/37 | Evitar previsão antes do intervalo curto e dívida FIFO |
| 3 | Ajustar a espera de retorno apenas quando houver folga | Menos variação sem segurar o real atual | Comparar p95 simulado e taxa real. Rejeitar se piorar a resposta |
| 4 | Orçamento de busca antecipado e composição equivalente | Reduzir trabalho antes do recuo | Exigir custo de GPU concluído. Sem reduzir resolução por espera de CPU |
| 5 | Comparação por fase, Vulkan e pacote | Detectar regressões em Livre, menu, escala e troca de perfil | Auditar envio útil, validação, persistência e reversão |

Abaixo de 30 reais, o teto com um extra por real é duas vezes a taxa de entrada. Uma previsão adicional sem novo par ou uma cópia não conta como solução. Resultados, variações rejeitadas e limites ficam em [VALIDACAO.md](VALIDACAO.md).

## Decisões depois dos ensaios

1. Manter o relógio de 30 e a recuperação do caminho imediato. Em 27–30 reais desapareceram as retenções planejadas no replay. A ação de proteção por GPU cara continua prioritária.
2. Condicionar o ajuste de retorno a 40 à fase confirmada. A tentativa sem essa condição aumentou o p95 do real na fila simulada. A espera adiantada deve ser descontada no próximo prazo, mesmo quando o jogo retorna em menos de 1,15 ms.
3. Manter o orçamento adaptativo no código da camada. Antes de encurtar uma busca são necessários tempos válidos de GPU e margem pequena até o prazo. O motor ainda exige um par compatível. A primeira busca e a grade reduzida conservam a proteção de qualidade da .14.
4. Descartar o shader experimental. Distribuir as amostras pelas coordenadas locais e sair cedo quando as cores eram iguais conservou a cobertura dos blocos, mas piorou o desempenho na [comparação com o mesmo agendador](validacao/composicao-60-v15.csv). O shader final é idêntico ao da .14. Não há evidência em RDNA 2 para justificar esse risco.
5. Manter os dois trabalhos em voo, as cópias que alimentam o histórico e as regras de posse de imagem. Antecipar a aquisição do extra poderia consumir a imagem necessária ao próximo real. A .15 não acrescenta espera de fence, armazenamento de imagens ou sincronização global.
6. Separar variação do prazo e deslocamento previsto. No primeiro ensaio, a compensação do atraso de despertar aumentou o erro de contorno em pares de 30 reais. O meio passo fica estável quando três intervalos consecutivos confirmam os 30 reais. Em 40, a mesma regra se aplica apenas à cadência uniforme sem confirmação de fase. Quando a espera do limitador pode ser ajustada, preserva-se o horizonte de cada intervalo.
