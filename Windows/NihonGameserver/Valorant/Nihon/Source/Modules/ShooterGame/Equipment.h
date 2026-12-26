#pragma once
// Objets equipes au lobby, gardes dans Ares_Equipement.txt a cote du jeu. Une ligne par choix :
//   skin   <fiche de l'arme>  <fiche du skin>
//   chroma <fiche de l'arme>  <fiche de la couleur>
//   charm  <fiche de l'arme>  <fiche du porte-bonheur>
//   spray  <emplacement>      <fiche du tag>
//   card / title  -           <fiche>
// Le menu ecrit ce fichier ; le serveur local le lit quand il cree une arme (AresInventory.cpp).
// Effacer le fichier remet les skins d'origine du serveur.
#include <fstream>
#include <map>
#include <string>

using FEquipment = std::map<std::pair<std::string, std::string>, std::string>;

inline const char* kEquipmentFile = "Ares_Equipement.txt";

inline FEquipment ReadEquipment()
{
    FEquipment Choices;
    std::ifstream File(kEquipmentFile);
    std::string Kind, Slot, Asset;
    while (File >> Kind >> Slot >> Asset)
        if (Asset.compare(0, 6, "/Game/") == 0)
            Choices[{ Kind, Slot }] = Asset;
    return Choices;
}

inline bool WriteEquipment(const FEquipment& Choices)
{
    std::ofstream File(kEquipmentFile, std::ios::trunc);
    for (const auto& Choice : Choices)
        File << Choice.first.first << ' ' << Choice.first.second << ' ' << Choice.second << '\n';
    File.flush();
    return File.good();
}

inline std::string EquippedPath(const char* Kind, const std::string& Slot)
{
    const FEquipment Choices = ReadEquipment();
    const auto Found = Choices.find({ Kind, Slot });
    return Found == Choices.end() ? "" : Found->second;
}
