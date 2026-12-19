#pragma once

// Studio dos Mochileiros 1.12.08 - horas impressas de cada impressora (Hugo, 18/12/2026: "quando estiver em dispositivos,
// tem como eu exibir a quantidade de horas que aquela impressora imprimiu?").
//
// A impressora não manda o contador que aparece na tela dela. Na Bambu, a nuvem guarda cada impressão (o que foi pelo
// Bambu Studio, pelo Handy, pelo MakerWorld e por nós), com começo, fim e tempo: somando o histórico daquela impressora
// sai um número bem perto do real. Fica de fora só o que foi do cartão de memória ou só em modo LAN.
// A conta é feita em segundo plano, guardada em studio_horas.json na pasta de dados e refeita de 6 em 6 horas.

#include <string>

namespace Slic3r { namespace GUI {

namespace StudioHoras {

// "1.284 h impressas - 912 impressões", ou vazio enquanto não sabe.
std::string texto(const std::string& dev_id);
// De onde veio o número, para a dica ("histórico da nuvem Bambu").
std::string fonte(const std::string& dev_id);
// Pede a conta em segundo plano quando a última tem mais de 6 h. Pode ser chamada a toda hora.
void pedir(const std::string& dev_id);

// 1.12.10 (Hugo, 19/12/2026: "não deixe nada de fora"): as marcas que não passam um contador (Creality de fábrica,
// Flashforge, Elegoo, Anycubic) têm as horas contadas pelo próprio Studio, num arquivo à parte
// (studio_horas_contadas.json): enquanto vê a impressora imprimindo, ou pelo tempo previsto do arquivo quando a marca não
// diz a situação. Começa no dia em que a impressora foi ligada ao Studio.
void somar(const std::string& chave, double segundos, int impressoes = 1);
// "12 h impressas - 9 impressões" das horas contadas pelo Studio, ou vazio.
std::string contadas(const std::string& chave);
// Chamada a cada leitura de uma impressora sem contador: conta o tempo entre começar e parar de imprimir.
void viu(const std::string& chave, bool imprimindo);

// 1.12.10: a caixa "Mostrar" do Ver impressoras. A escondida sai da aba Dispositivo, do Imprimir placa e das listas de
// envio; continua no Ver impressoras para voltar. Guardado em studio_ocultas.json, só neste computador.
bool oculta(const std::string& chave);
void ocultar(const std::string& chave, bool esconder);

} // namespace StudioHoras

}} // namespace Slic3r::GUI
