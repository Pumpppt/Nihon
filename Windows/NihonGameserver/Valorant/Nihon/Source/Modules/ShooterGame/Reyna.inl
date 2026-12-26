// Reyna (Vampire), inclus par Abilities.inl, apres Cypher.inl.
//
// Les blueprints attendent des annonces d'elimination et des soins que l'exe n'emet plus. Le GS
// annonce les eliminations (orbes, minuteur de l'ultime), donne lui-meme la vie et le
// surbouclier, tient compte de l'invincibilite, et reduit la vue des bots devant l'oeil.

static const float kOverhealMax = 50.f; // bouclier d'armure compris
static const uint64 kOverhealTime = 27000;

static std::vector<FSovaEvent> ReynaEvents;
struct FReynaKill { AShooterPlayerController* PC; FKept Victim; FVector At; uint64 Time; int Step; };
static std::vector<FReynaKill> ReynaKills;

struct FReynaObject
{
    FKept Actor;
    char Kind = 0; // H orbe, A orbe automatique de l'ultime, L oeil
    FVector At;
    uint64 Born = 0;
    uint64 HealAt = 0, LastAt = 0, SeenAt = 0;
    float Done = 0.f;
    bool bBlood = false;
};
static std::vector<FReynaObject> ReynaObjects;

struct FReyna
{
    uint64 ScanUntil = 0;
    int Charges = 0;                     // vues avant la derniere utilisation
    uint64 SpendAt = 0;
    bool bKey[2] = {};                   // 0 soin, 1 fuite
    uint64 KeyAt[2] = {}, DoneAt[2] = {};
    uint64 DismissUntil = 0;
    bool bInvisible = false;
    uint64 UltCheckAt = 0, UltUntil = 0;
    std::string UltState;
    uint64 ThrowAt = 0;                  // oeil lance
    FVector EyeAt;
    uint64 BloodUntil = 0, BloodStep = 0; // surbouclier
    bool bBlood = false;
};
static std::unordered_map<AShooterPlayerController*, FReyna> Reynas;

static void OnReynaState(UObject* Ability, UObject* State) // Sova.inl
{
    const std::string Name = State->GetName();
    const uint64 Now = GetTickCount64();
    if (!ReynaEvents.empty() && ReynaEvents.back().Item.Object == Ability && ReynaEvents.back().State == Name && Now - ReynaEvents.back().At < 60)
        return;
    if (ReynaEvents.size() < 100)
        ReynaEvents.push_back({ FKept(Ability), Name, Now });
}

static bool IsReyna(AShooterCharacter* Character) { return Character && Character->Class->GetName().find("Vampire") == 0; }

static void OnReynaKill(AShooterPlayerController* PC, AShooterCharacter* Victim) // Bots.inl, HitBot
{
    if (PC && Victim && IsReyna(PC->CachedShooterCharacter) && ReynaKills.size() < 20)
        ReynaKills.push_back({ PC, FKept(Victim), Victim->K2_GetActorLocation(), GetTickCount64(), 0 });
}

static bool IsDismissed(AShooterCharacter* Character)
{
    for (auto& Pair : Reynas)
        if (GetTickCount64() < Pair.second.DismissUntil && Pair.first->CachedShooterCharacter == Character)
            return true;
    return false;
}

static bool IsVanished(AShooterCharacter* Character) // invisible pour les bots
{
    for (auto& Pair : Reynas)
        if (Pair.second.bInvisible && GetTickCount64() < Pair.second.DismissUntil && Pair.first->CachedShooterCharacter == Character)
            return true;
    return false;
}

// Fonction de blueprint dont un parametre est la victime ; les autres restent vides.
static bool CallAbout(UObject* Object, const char* Name, const char* Label, UObject* Value)
{
    UFunction* Function = Object ? Object->Class->FindFunction(Name) : nullptr;
    alignas(16) uint8 Parms[0x200] = {};
    bool bFilled = false;
    for (UField* Field = Function ? Function->Children : nullptr; Field; Field = Field->Next)
    {
        if (Field->Class->GetName() != "ObjectProperty" || Field->GetName().find(Label) == std::string::npos)
            continue;
        UProperty* Property = (UProperty*)Field;
        if (!(Property->PropertyFlags & 0x80) || Property->Offset + 8 > (int)sizeof(Parms)) // CPF_Parm
            continue;
        *(UObject**)(Parms + Property->Offset) = Value;
        bFilled = true;
    }
    if (!bFilled)
    {
        AresLog("[Reyna] %s: %s sans parametre %s", NameOf(Object).c_str(), Name, Label);
        return false;
    }
    Object->ProcessEvent(Function, Parms);
    return true;
}

static UActorComponent* PartOf(AActor* Actor, const char* ClassName)
{
    UClass* Class = Actor ? ClassNamed(ClassName) : nullptr;
    return Class ? Actor->GetComponentByClass(Class) : nullptr;
}

static UObject* UltimateSwitch(AShooterCharacter* Character) { return ReadIf(FindAbility(Character, "Ability_Vampire_X"), "InternalBool_SteroidActive"); }
static bool IsFrenzied(AShooterCharacter* Character) { return IsSet(UltimateSwitch(Character), "InternalBool"); }

// --- Vie et surbouclier ---------------------------------------------------------------------
static UDamageSectionComponent* BloodOf(AShooterCharacter* Character)
{
    UActorComponent* Component = PartOf(Character, "DamageSection_Vampire_Q_Heal_BloodArmor_C");
    return Component ? Component->Cast<UDamageSectionComponent>() : nullptr;
}

static float AbsorbBlood(AShooterCharacter* Character, float Damage) // Hurt
{
    if (!IsReyna(Character))
        return Damage;
    UDamageSectionComponent* Blood = BloodOf(Character);
    if (!Blood || Blood->Life <= 0.f)
        return Damage;
    const float Absorbed = min(Blood->Life, Damage);
    SetLife(Blood, Blood->Life - Absorbed);
    AresLog("[Reyna] surbouclier: absorbe %.0f, reste %.0f", Absorbed, Blood->Life);
    return Damage - Absorbed;
}

static void LoseBlood(AShooterPlayerController* PC, FReyna& Reyna)
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    if (UDamageSectionComponent* Blood = BloodOf(Character))
        if (Blood->Life > 0.f)
            SetLife(Blood, 0.f);
    CallSimple(PartOf(FindAbility(Character, "Ability_Vampire_Q"), "Comp_Equippable_Vampire_4_BloodArmor_C"), "BloodArmorLost");
    Reyna.bBlood = false;
    Reyna.BloodUntil = 0;
    Character->ForceNetUpdate();
    AresLog("[Reyna] surbouclier termine");
}

static void GiveBlood(AShooterPlayerController* PC, FReyna& Reyna, FReynaObject& Orb, float Amount)
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    UDamageSectionComponent* Blood = BloodOf(Character);
    if (!Blood)
        return;
    UDamageSectionComponent* Shield = GetSection(Character, EDamageSectionType::Shield);
    const float Max = max(0.f, kOverhealMax - (Shield && Shield != Blood ? Shield->Life : 0.f));
    const float Before = Blood->Life, Wanted = min(Max, Before + Amount);
    if (Wanted <= Before)
        return;
    if (Blood->MaximumLife < kOverhealMax)
        Blood->MaximumLife = kOverhealMax;
    if (!Orb.bBlood) // la premiere fois, le blueprint attache la barre et joue l'effet
    {
        Orb.bBlood = true;
        struct { UObject* Pool; float Amount, Healed; } Parms{ Orb.Actor.Actor(), Amount, 0.f };
        UActorComponent* Armor = PartOf(FindAbility(Character, "Ability_Vampire_Q"), "Comp_Equippable_Vampire_4_BloodArmor_C");
        CallWith(Armor, "AddOverheal", Parms);
        AresLog("[Reyna] surbouclier: jeu %.1f -> %.1f (max %.0f), attache=%s", Before, Blood->Life, Max, NameOf(Blood->DamageOwner).c_str());
    }
    if (Blood->Life < Wanted)
        SetLife(Blood, Wanted);
    Blood->bAlive = true;
    Reyna.bBlood = true;
    Reyna.BloodUntil = GetTickCount64() + kOverhealTime + 300;
}

static void TickBlood(AShooterPlayerController* PC, FReyna& Reyna)
{
    if (!Reyna.bBlood)
        return;
    UDamageSectionComponent* Blood = BloodOf(PC->CachedShooterCharacter);
    const uint64 Now = GetTickCount64();
    if (!Blood || Blood->Life <= 0.f || IsPlayerDead(PC))
        LoseBlood(PC, Reyna);
    else if (Now > Reyna.BloodUntil && Now >= Reyna.BloodStep) // il fond de 50 par seconde
    {
        Reyna.BloodStep = Now + 100;
        SetLife(Blood, max(0.f, Blood->Life - 5.f));
    }
}

// Vrai tant que l'orbe soigne encore.
static bool TickHeal(FReynaObject& Orb, AActor* Actor, AShooterPlayerController* PC)
{
    const uint64 Now = GetTickCount64();
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    if (IsPlayerDead(PC))
        return false;
    if (Orb.Kind == 'A' || IsClear(EyeOf(Character), Orb.At, Character, Actor))
        Orb.SeenAt = Now;
    else if (Now - Orb.SeenAt > 600)
    {
        AresLog("[Reyna] orbe perdue de vue");
        return false;
    }
    if (Now - Orb.LastAt < 100)
        return true;
    const float Amount = min(100.f - Orb.Done, (Now - Orb.LastAt) * 100.f / 3000.f);
    Orb.LastAt = Now;
    Orb.Done += Amount;
    if (Orb.SeenAt == Now)
    {
        UDamageSectionComponent* Health = GetSection(Character, EDamageSectionType::Health);
        const float Missing = Health ? max(0.f, Health->MaximumLife - Health->Life) : 0.f;
        if (Missing > 0.f)
            SetLife(Health, Health->Life + min(Missing, Amount));
        if (Amount > Missing)
            GiveBlood(PC, Reynas[PC], Orb, Amount - Missing);
        Character->ForceNetUpdate();
    }
    return Orb.Done < 99.9f;
}

// --- Objets ---------------------------------------------------------------------------------
static void FindReynaObjects()
{
    static uint64 Next = 0;
    if (GetTickCount64() < Next)
        return;
    Next = GetTickCount64() + 50;
    static std::unordered_map<UClass*, char> Kinds;
    for (AGameObject* Actor : GetObjectsOfClass<AGameObject>())
    {
        auto It = Kinds.find(Actor->Class);
        if (It == Kinds.end())
        {
            const std::string Class = Actor->Class->GetName();
            char Kind = 0;
            if (Class.find("GameObject_Vampire_Q_Heal_HealPool") == 0)
                Kind = Class.find("AutoActivate") != std::string::npos ? 'A' : 'H';
            else if (Class.find("GameObject_Vampire_4_Nearsight") == 0)
                Kind = 'L';
            It = Kinds.emplace(Actor->Class, Kind).first;
        }
        if (!It->second || Actor->bActorIsBeingDestroyed || Actor->GetName().find("Default__") == 0)
            continue;
        bool bKnown = false;
        for (const FReynaObject& Known : ReynaObjects)
            bKnown |= Known.Actor.Object == Actor && Known.Actor.Index == Actor->Index;
        if (bKnown)
            continue;
        FReynaObject Fresh;
        Fresh.Actor = FKept(Actor);
        Fresh.Kind = It->second;
        Fresh.At = Actor->K2_GetActorLocation();
        Fresh.Born = GetTickCount64();
        Actor->bAlwaysRelevant = true;
        AresLog("[Reyna] %c %s en (%.0f %.0f %.0f), lanceur=%s", Fresh.Kind, Actor->GetName().c_str(), Fresh.At.X, Fresh.At.Y, Fresh.At.Z, NameOf(Actor->Instigator).c_str());
        ReynaObjects.push_back(Fresh);
    }
}

static AShooterPlayerController* MasterOf(AActor* Actor)
{
    AShooterPlayerController* Any = nullptr;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (!IsReyna(PC->CachedShooterCharacter))
            continue;
        if (PC->CachedShooterCharacter == Actor->Instigator)
            return PC;
        Any = PC;
    }
    return Any;
}

static bool IsActivated(AActor* Orb) { return IsSet(ReadIf(Orb, "ActivatableActor_Selectable_Component"), "IsActivated"); }

static FReynaObject* UsableOrb(AShooterPlayerController* PC)
{
    const FVector Eye = EyeOf(PC->CachedShooterCharacter), Way = LookOf(PC->GetControlRotation());
    FReynaObject* Best = nullptr;
    float BestFront = 0.5f; // 60 degres, comme le jeu
    for (FReynaObject& Orb : ReynaObjects)
    {
        AActor* Actor = Orb.Kind == 'H' && !Orb.HealAt ? Orb.Actor.Actor() : nullptr;
        if (!Actor || IsActivated(Actor))
            continue;
        const float Distance = max(1.f, Distance3D(Eye, Orb.At));
        const float Front = ((Orb.At.X - Eye.X) * Way.X + (Orb.At.Y - Eye.Y) * Way.Y + (Orb.At.Z - Eye.Z) * Way.Z) / Distance;
        if (Front < BestFront || !IsClear(Eye, Orb.At, PC->CachedShooterCharacter, Actor))
            continue;
        Best = &Orb;
        BestFront = Front;
    }
    return Best;
}

static void LeerAt(FReynaObject& Leer, AActor* Actor)
{
    const uint64 Now = GetTickCount64();
    if (Now - Leer.Born < 600)
        return;
    static uint64 Next = 0;
    if (Now < Next)
        return;
    Next = Now + 50;
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn || Bot.bDead)
            continue;
        const FVector Eye = EyeOf(Bot.Pawn);
        const float Distance = max(1.f, Distance2D(Eye, Leer.At)), Yaw = Bot.Yaw * 0.01745329f;
        const float Front = ((Leer.At.X - Eye.X) * cosf(Yaw) + (Leer.At.Y - Eye.Y) * sinf(Yaw)) / Distance;
        if (Distance > 4000.f || Front < 0.61f || !IsClear(Eye, Leer.At, Bot.Pawn, Actor)) // 52 degres
            continue;
        if (Now >= Bot.NearsightUntil)
            AresLog("[Reyna] bot %d a la vue reduite par l'oeil", Bot.Index);
        Bot.NearsightUntil = Now + 200;
    }
}

static void TickReynaObjects()
{
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < ReynaObjects.size();)
    {
        FReynaObject& Object = ReynaObjects[i];
        AActor* Actor = Object.Actor.Actor();
        AShooterPlayerController* PC = Actor ? MasterOf(Actor) : nullptr;
        bool bKeep = PC != nullptr;
        if (bKeep && Object.Kind == 'L')
        {
            LeerAt(Object, Actor);
            if (Now - Object.Born > 3000) // 2,6 s dans le jeu
                bKeep = false;
        }
        else if (bKeep)
        {
            if (!Object.HealAt && (Object.Kind == 'A' || IsActivated(Actor)))
            {
                Object.HealAt = Object.LastAt = Object.SeenAt = Now;
                Actor->SetActorTickEnabled(false); // le GS soigne a la place du blueprint
                AresLog("[Reyna] soin commence (%s)", Object.Kind == 'A' ? "ultime" : "orbe");
            }
            if (Object.HealAt && !TickHeal(Object, Actor, PC))
            {
                AresLog("[Reyna] soin fini: %.0f points", Object.Done);
                CallSimple(Actor, "HealComplete");
                bKeep = false;
            }
            else if (!Object.HealAt && Now - Object.Born > 6000)
                bKeep = false;
        }
        if (bKeep)
        {
            ++i;
            continue;
        }
        if (Actor && !Actor->bActorIsBeingDestroyed)
            Actor->K2_DestroyActor();
        ReynaObjects.erase(ReynaObjects.begin() + i);
    }
}

// --- Eliminations ---------------------------------------------------------------------------
static void TickReynaKills()
{
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < ReynaKills.size();)
    {
        FReynaKill& Kill = ReynaKills[i];
        const std::vector<AShooterPlayerController*> Players = GetPlayers();
        AActor* Victim = Kill.Victim.Actor();
        if (std::find(Players.begin(), Players.end(), Kill.PC) == Players.end() || !Victim || IsPlayerDead(Kill.PC) || !IsReyna(Kill.PC->CachedShooterCharacter))
        {
            ReynaKills.erase(ReynaKills.begin() + i);
            continue;
        }
        AShooterCharacter* Character = Kill.PC->CachedShooterCharacter;
        FReyna& Reyna = Reynas[Kill.PC];
        const bool bUlt = IsFrenzied(Character);
        if (!Kill.Step)
        {
            Kill.Step = 1;
            Reyna.ScanUntil = Now + 6000;
            CallAbout(PartOf(Character, "Comp_Vampire_SpawnBloodPool_C"), "GenerateKillEffects", "Victim", Victim);
            if (bUlt) // l'ultime repart pour 30 s
            {
                Reyna.UltUntil = Now + 30000;
                UObject* Wait = ReadIf(FindAbility(Character, "Ability_Vampire_X"), "StateComponent_TimedState_WaitForKill");
                if (Wait && Reyna.UltState == "StateComponent_TimedState_WaitForKill")
                    CallAbout(Wait, "OnAuthGotKill_Event_0", "Victim", Victim);
            }
            ++i;
            continue;
        }
        if (Now - Kill.Time < 250)
        {
            ++i;
            continue;
        }
        bool bOrb = false, bAuto = false;
        for (const FReynaObject& Object : ReynaObjects)
            if (Object.Born + 50 >= Kill.Time && Distance2D(Object.At, Kill.At) < 200.f)
            {
                bOrb |= Object.Kind == 'H';
                bAuto |= Object.Kind == 'A';
            }
        UResourceComponent* Charges = ChargesOf(FindAbility(Character, "Ability_Vampire_Q"));
        const int32 Left = Charges ? Charges->AuthResourceAmount : 0;
        AresLog("[Reyna] elimination: orbe=%d automatique=%d, charges=%d ultime=%d", (int)bOrb, (int)bAuto, Left, (int)bUlt);
        const FVector At(Kill.At.X, Kill.At.Y, Kill.At.Z + 25.f);
        if (!bOrb && (Left > 0 || bUlt))
            SpawnForSova("GameObject_Vampire_Q_Heal_HealPool_High_C", At, nullptr);
        if (!bAuto && bUlt)
            SpawnForSova("GameObject_Vampire_Q_Heal_HealPool_AutoActivate_C", At, nullptr);
        ReynaKills.erase(ReynaKills.begin() + i);
    }
}

// --- Etats des sorts ------------------------------------------------------------------------
static void Dismiss(AShooterPlayerController* PC, FReyna& Reyna, uint64 At, bool bInvisible)
{
    Reyna.DismissUntil = At + 2000;
    Reyna.bInvisible = bInvisible;
    if (bInvisible)
        for (FBot& Bot : Bots)
            if (Bot.Target == PC)
                Bot.Target = nullptr;
    AresLog("[Reyna] fuite: invincible 2 s%s", bInvisible ? " et invisible" : "");
}

static void HandleReynaEvent(const FSovaEvent& Event)
{
    AAresEquippable* Item = (AAresEquippable*)Event.Item.Actor();
    if (!Item)
        return;
    const std::string Name = Item->GetName();
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (!OwnsItem(PC->CachedShooterCharacter, Item))
            continue;
        FReyna& Reyna = Reynas[PC];
        static int Lines = 0;
        if (Lines++ < 500)
            AresLog("[Reyna] %s: %s", Name.c_str(), Event.State.c_str());
        if (IsPlayerDead(PC))
            return;
        const bool bHeal = Name.find("Ability_Vampire_Q") == 0, bEscape = Name.find("Ability_Vampire_E") == 0;
        if (bHeal || bEscape)
        {
            if (Event.State == "ConsumeResourcesState")
                Reyna.SpendAt = Event.At + 200;
            if (Event.State.find("ActivateContextActors") == 0 || Event.State.find("DestroyContextActors") == 0)
                Reyna.DoneAt[bEscape ? 1 : 0] = Event.At;
            if (Event.State == "InvulnOnlyBuff" || Event.State == "InvisAndInvulnBuff")
                Dismiss(PC, Reyna, Event.At, Event.State == "InvisAndInvulnBuff");
            else if (bEscape && Event.State.find("UnequipDelay") == 0)
                Reyna.DismissUntil = 0; // rappuyer arrete la fuite
        }
        else if (Name.find("Ability_Vampire_4") == 0)
        {
            Reyna.ScanUntil = max(Reyna.ScanUntil, Event.At + 6000);
            if (Event.State == "ProjectileThrowState")
            {
                const FVector Eye = EyeOf(PC->CachedShooterCharacter), Way = LookOf(PC->GetControlRotation());
                Reyna.ThrowAt = Event.At + 1700;
                Reyna.EyeAt = FVector(Eye.X + Way.X * 1000.f, Eye.Y + Way.Y * 1000.f, Eye.Z + Way.Z * 1000.f);
            }
        }
        else if (Name.find("Ability_Vampire_X") == 0)
        {
            Reyna.UltState = Event.State;
            if (Event.State == "TimedState_CastDelay")
            {
                Reyna.UltCheckAt = Event.At + 300;
                Reyna.UltUntil = Event.At + 31000;
                AresLog("[Reyna] ultime lancee");
                SpendOmenUltimate(PC);
            }
        }
        return;
    }
}

static void TickReynaAbilities(AShooterPlayerController* PC, FReyna& Reyna)
{
    const uint64 Now = GetTickCount64();
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    const bool bDead = IsPlayerDead(PC), bUlt = IsFrenzied(Character);
    UResourceComponent* Charges = ChargesOf(FindAbility(Character, "Ability_Vampire_Q"));
    if (Reyna.SpendAt && Now >= Reyna.SpendAt)
    {
        Reyna.SpendAt = 0;
        const bool bGame = !Charges || Charges->AuthResourceAmount < Reyna.Charges;
        if (!bGame && Reyna.Charges > 0)
            SetCharges(Charges, Reyna.Charges - 1);
        AresLog("[Reyna] charge depensee par %s, reste %d", bGame ? "le jeu" : "le GS", Charges ? Charges->AuthResourceAmount : -1);
    }

    // Le serveur juge parfois l'orbe invisible alors que le joueur la voit : second essai ici.
    UAresInputStateComponent* Input = GetInput(Character);
    for (int i = 0; i < 2; i++)
    {
        const bool bKey = IsKeyDown(Input, kActivationKeys + 4 + i);
        if (bKey && !Reyna.bKey[i])
            Reyna.KeyAt[i] = Now;
        Reyna.bKey[i] = bKey;
        if (!Reyna.KeyAt[i] || Now - Reyna.KeyAt[i] < 700)
            continue;
        const bool bDone = Reyna.DoneAt[i] + 100 >= Reyna.KeyAt[i];
        Reyna.KeyAt[i] = 0;
        const bool bCan = !bDone && !bDead && !Reyna.SpendAt && (bUlt ? i == 1 : Reyna.Charges > 0) && Now >= Reyna.DismissUntil;
        FReynaObject* Orb = bCan ? UsableOrb(PC) : nullptr;
        if (!Orb)
            continue;
        AActor* Actor = Orb->Actor.Actor();
        AresLog("[Reyna] %s fait par le GS", i ? "fuite" : "soin");
        if (!bUlt && Charges)
            SetCharges(Charges, Charges->AuthResourceAmount - 1);
        if (i)
        {
            Actor->K2_DestroyActor();
            Dismiss(PC, Reyna, Now, bUlt);
        }
        else
            CallWith(ReadIf(Actor, "ActivatableActor_Selectable_Component"), "AuthActivate", Character);
    }
    if (Charges && !Reyna.SpendAt)
        Reyna.Charges = Charges->AuthResourceAmount;

    if (Reyna.ThrowAt && Now >= Reyna.ThrowAt)
    {
        bool bThere = false;
        for (const FReynaObject& Object : ReynaObjects)
            bThere |= Object.Kind == 'L';
        if (!bThere)
        {
            for (AProjectile* Projectile : GetObjectsOfClass<AProjectile>())
                if (!Projectile->bActorIsBeingDestroyed && Projectile->GetName().find("Projectile_Vampire_4") == 0)
                    Projectile->K2_DestroyActor();
            SpawnForSova("GameObject_Vampire_4_NearsightAOE_Source_C", Reyna.EyeAt, nullptr);
        }
        AresLog("[Reyna] oeil ouvert par %s", bThere ? "le jeu" : "le GS");
        Reyna.ThrowAt = 0;
    }

    if (Reyna.UltCheckAt && Now >= Reyna.UltCheckAt)
    {
        Reyna.UltCheckAt = 0;
        AresLog("[Reyna] ultime active: %s", bUlt ? "par le jeu" : "par le GS");
        if (!bUlt)
            CallWith(UltimateSwitch(Character), "SetBranchBool", true);
    }
    if (Reyna.UltUntil && (bDead || Now > Reyna.UltUntil + 1500))
    {
        if (bUlt)
            CallWith(UltimateSwitch(Character), "SetBranchBool", false);
        AresLog("[Reyna] ultime finie (%s)", bDead ? "mort" : bUlt ? "par le GS" : "par le jeu");
        Reyna.UltUntil = 0;
    }
    TickBlood(PC, Reyna);
}

static void TickReyna()
{
    const std::vector<FSovaEvent> Events = std::move(ReynaEvents);
    ReynaEvents.clear();
    for (const FSovaEvent& Event : Events)
        HandleReynaEvent(Event);

    bool bScan = false, bAny = false;
    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    for (auto It = Reynas.begin(); It != Reynas.end();) // joueur parti : pointeur perime
        It = std::find(Players.begin(), Players.end(), It->first) == Players.end() ? Reynas.erase(It) : std::next(It);
    for (AShooterPlayerController* PC : Players)
        if (IsReyna(PC->CachedShooterCharacter))
        {
            bAny = true;
            bScan |= GetTickCount64() < Reynas[PC].ScanUntil;
        }
    if (!bAny)
    {
        ReynaKills.clear();
        return;
    }
    if (bScan)
        FindReynaObjects();
    TickReynaKills();
    for (AShooterPlayerController* PC : Players)
        if (IsReyna(PC->CachedShooterCharacter))
            TickReynaAbilities(PC, Reynas[PC]);
    TickReynaObjects();
}

static void ResetReyna(bool bNewRound) // debut de manche, ou erreur
{
    const std::vector<FReynaObject> Old = std::move(ReynaObjects);
    ReynaObjects.clear();
    ReynaEvents.clear();
    ReynaKills.clear();
    if (bNewRound)
    {
        for (const FReynaObject& Object : Old)
            if (AActor* Actor = Object.Actor.Actor())
                Actor->K2_DestroyActor();
        for (AShooterPlayerController* PC : GetPlayers())
        {
            auto It = Reynas.find(PC);
            if (It == Reynas.end() || !IsReyna(PC->CachedShooterCharacter))
                continue;
            if (It->second.bBlood)
                LoseBlood(PC, It->second);
            if (IsFrenzied(PC->CachedShooterCharacter))
                CallWith(UltimateSwitch(PC->CachedShooterCharacter), "SetBranchBool", false);
        }
    }
    Reynas.clear();
}
