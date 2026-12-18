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

} // namespace StudioHoras

}} // namespace Slic3r::GUI
