// Sage (Thorne), inclus par Abilities.inl, apres Reyna.inl.
//
// Le GS verifie que la zone et le mur existent (sinon il les cree), donne lui-meme la vie des
// soins si le jeu ne le fait pas, ralentit les bots dans la zone, et rend le mur solide pour
// les bots et les balles : vie, usure, durcissement et destruction segment par segment.

static const uint64 kIceRise = 700;   // le segment sort du sol
static const uint64 kIceHard = 3000;  // 400 -> 800 points de vie
static const uint64 kIceWear = 6000;  // il commence a s'user
static const uint64 kIceTime = 40000;
static const float kSlowRadius = 430.f; // 15 cases de 2 m

static std::vector<FSovaEvent> SageEvents;

struct FIce // un des quatre segments
{
    FKept Actor;
    FVector At;
    float X = 1.f, Y = 0.f; // direction de sa face
    uint64 Born = 0, WearAt = 0, BrokenAt = 0;
    float Life = 400.f; // derniere valeur vue
    bool bHard = false;
};
static std::vector<FIce> IceWall;

struct FSageObject // Z zone, P projectile, M mur
{
    FKept Actor;
    char Kind;
    FVector At;
    uint64 Born;
    std::vector<AShooterCharacter*> Slowed = {};
    uint64 GoneAt = 0;
};
static std::vector<FSageObject> SageObjects;

struct FMend // soin en cours
{
    AShooterPlayerController* PC;
    float Amount, Seconds;
    uint64 From, LastAt;
    float Done = 0.f, Spare = 0.f, LastLife = 0.f;
    float Game = 0.f; // donne par le jeu
};
static std::vector<FMend> Mends;

struct FSage
{
    uint64 ScanUntil = 0;
    uint64 WallAt = 0, WallFrom = 0; // verification du mur
    FVector WallSpot;
    float WallYaw = 0.f, Turned = 0.f;
    uint64 SpendAt = 0;
    std::string SpendItem;
    int Before = 0, Charges[2] = {}; // mur, soin
    uint64 ReadyAt = 0;              // soin de nouveau disponible
};
static std::unordered_map<AShooterPlayerController*, FSage> Sages;

static void OnSageState(UObject* Ability, UObject* State) // Sova.inl
{
    const std::string Name = State->GetName();
    const uint64 Now = GetTickCount64();
    if (!SageEvents.empty() && SageEvents.back().Item.Object == Ability && SageEvents.back().State == Name && Now - SageEvents.back().At < 60)
        return;
    if (SageEvents.size() < 100)
        SageEvents.push_back({ FKept(Ability), Name, Now });
}

static bool IsSage(AShooterCharacter* Character) { return Character && Character->Class->GetName().find("Thorne") == 0; }

// --- Mur -------------------------------------------------------------------------------------
// Boite orientee : 70 d'epaisseur, 260 de large, 275 de haut. Rend le segment le plus proche
// touche, et la fraction du trajet. Partir de l'interieur ne compte pas, pour pouvoir en sortir.
static int IceOnWay(const FVector& From, const FVector& To, AActor* A, AActor* B, float& Best)
{
    int Found = -1;
    Best = 1.f;
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < IceWall.size(); i++)
    {
        const FIce& Ice = IceWall[i];
        if (Ice.BrokenAt || Now - Ice.Born < kIceRise || (Ice.Actor.Object && (Ice.Actor.Object == A || Ice.Actor.Object == B)))
            continue;
        const float Start[3] = { (From.X - Ice.At.X) * Ice.X + (From.Y - Ice.At.Y) * Ice.Y, (From.Y - Ice.At.Y) * Ice.X - (From.X - Ice.At.X) * Ice.Y, From.Z - Ice.At.Z };
        const float Way[3] = { (To.X - From.X) * Ice.X + (To.Y - From.Y) * Ice.Y, (To.Y - From.Y) * Ice.X - (To.X - From.X) * Ice.Y, To.Z - From.Z };
        const float Low[3] = { -35.f, -132.f, -20.f }, High[3] = { 35.f, 132.f, 275.f };
        float In = 0.f, Out = 1.f;
        bool bHit = true, bInside = true;
        for (int Axis = 0; Axis < 3 && bHit; Axis++)
        {
            bInside &= Start[Axis] > Low[Axis] && Start[Axis] < High[Axis];
            if (fabsf(Way[Axis]) < 0.001f)
            {
                bHit = Start[Axis] > Low[Axis] && Start[Axis] < High[Axis];
                continue;
            }
            float First = (Low[Axis] - Start[Axis]) / Way[Axis], Last = (High[Axis] - Start[Axis]) / Way[Axis];
            if (First > Last)
                std::swap(First, Last);
            In = max(In, First);
            Out = min(Out, Last);
            bHit = In <= Out;
        }
        if (bHit && !bInside && In < Best)
        {
            Best = In;
            Found = (int)i;
        }
    }
    return Found;
}

static bool IsIced(const FVector& From, const FVector& To, AActor* A, AActor* B) // Bots.inl, IsClear
{
    float Part;
    return !IceWall.empty() && IceOnWay(From, To, A, B, Part) >= 0;
}

static UDamageSectionComponent* IceLife(AActor* Actor)
{
    static std::unordered_map<UObject*, FKept> Known;
    FKept& Kept = Known[Actor];
    UObject* Found = Kept.Get();
    if (!Found || Found->Outer != Actor)
    {
        Found = ReadIf(Actor, "HealthSection");
        Kept = FKept(Found);
    }
    return Found ? Found->Cast<UDamageSectionComponent>() : nullptr;
}

static void DamageIce(FIce& Ice, float Damage, const char* By)
{
    AActor* Actor = Ice.Actor.Actor();
    UDamageSectionComponent* Section = Actor ? IceLife(Actor) : nullptr;
    if (!Section || Ice.BrokenAt)
        return;
    const float Before = Section->Life;
    SetLife(Section, max(0.f, Before - Damage));
    Ice.Life = Section->Life;
    Actor->FlushNetDormancy();
    Actor->ForceNetUpdate();
    if (By)
        AresLog("[Sage] mur touche par %s: %.0f -> %.0f / %.0f", By, Before, Section->Life, Section->MaximumLife);
}

static bool HitIce(AShooterCharacter* Shooter, const FVector& Eye, const FVector& Dir, const FGunInfo* Gun, float Plain, float Range) // Bots.inl, ShotFired
{
    if (IceWall.empty())
        return false;
    float Part = 1.f;
    const int Index = IceOnWay(Eye, FVector(Eye.X + Dir.X * Range, Eye.Y + Dir.Y * Range, Eye.Z + Dir.Z * Range), nullptr, nullptr, Part);
    if (Index < 0)
        return false;
    const float Distance = Part * Range, Front = max(0.f, Distance - 15.f);
    if (Front > 1.f && !IsClear(Eye, FVector(Eye.X + Dir.X * Front, Eye.Y + Dir.Y * Front, Eye.Z + Dir.Z * Front), Shooter, IceWall[Index].Actor.Actor()))
        return false; // un vrai mur est devant
    DamageIce(IceWall[Index], Gun ? floorf(GunDamage(*Gun, Distance)) : Plain, "le joueur");
    return true;
}

// Bot arrete par le mur : il lui tire dessus jusqu'a passer.
static bool BreakIce(FBot& Bot, const FVector& Eye, float DeltaTime) // Bots.inl, TickBot
{
    const uint64 Now = GetTickCount64();
    if (IceWall.empty() || Now >= Bot.IceUntil)
        return false;
    FIce* Best = nullptr;
    float Nearest = 260.f;
    for (FIce& Ice : IceWall)
        if (!Ice.BrokenAt && Ice.Actor.Actor() && Distance2D(Ice.At, Eye) < Nearest)
        {
            Best = &Ice;
            Nearest = Distance2D(Ice.At, Eye);
        }
    if (!Best)
    {
        Bot.IceUntil = 0;
        return false;
    }
    const float Wanted = atan2f(Best->At.Y - Eye.Y, Best->At.X - Eye.X) * 57.29578f;
    Bot.Yaw = TurnTo(Bot.Yaw, Wanted, 360.f * DeltaTime);
    if (Bot.ReloadUntil || Now < Bot.NextShot || fabsf(TurnTo(0.f, Wanted - Bot.Yaw, 180.f)) > 12.f)
        return true;
    if (Bot.Ammo <= 0)
    {
        Reload(Bot);
        return true;
    }
    StartFire(Bot);
    --Bot.Ammo;
    Bot.NextShot = Now + Bot.Gun->Interval;
    Bot.IceUntil = Now + 1500;
    DamageIce(*Best, floorf(GunDamage(*Bot.Gun, Nearest)), nullptr);
    return true;
}

static void AddIce(AActor* Actor)
{
    for (const FIce& Known : IceWall)
        if (Known.Actor.Object == Actor && Known.Actor.Index == Actor->Index)
            return;
    FIce Ice;
    Ice.Actor = FKept(Actor);
    Ice.At = Actor->K2_GetActorLocation();
    const FVector Front = Actor->GetActorForwardVector();
    const float Flat = max(0.01f, sqrtf(Front.X * Front.X + Front.Y * Front.Y));
    Ice.X = Front.X / Flat;
    Ice.Y = Front.Y / Flat;
    Ice.Born = GetTickCount64();
    if (!Actor->Instigator)
        Actor->Instigator = ThrowerOf(Actor->Class->GetName(), Ice.At);
    Actor->bAlwaysRelevant = true;
    UDamageSectionComponent* Section = IceLife(Actor);
    Ice.Life = Section ? Section->Life : 0.f;
    AresLog("[Sage] segment %s en (%.0f %.0f %.0f), vie=%.0f", Actor->GetName().c_str(), Ice.At.X, Ice.At.Y, Ice.At.Z, Ice.Life);
    IceWall.push_back(Ice);
}

static void TickIce()
{
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < IceWall.size();)
    {
        FIce& Ice = IceWall[i];
        AActor* Actor = Ice.Actor.Actor();
        UDamageSectionComponent* Section = Actor ? IceLife(Actor) : nullptr;
        if (!Section)
        {
            IceWall.erase(IceWall.begin() + i);
            continue;
        }
        if (Ice.BrokenAt)
        {
            if (Now - Ice.BrokenAt > 400) // le temps que l'effet parte
                Actor->K2_DestroyActor();
            ++i;
            continue;
        }
        const uint64 Age = Now - Ice.Born;
        if (!Ice.bHard && Age > kIceHard + 1500) // le blueprint durcit le mur vers 3 s
        {
            Ice.bHard = true;
            const bool bGame = Section->MaximumLife > 700.f;
            if (!bGame)
            {
                Section->MaximumLife = 800.f;
                SetLife(Section, max(1.f, Section->Life + 400.f));
            }
            Ice.Life = Section->Life;
            Ice.WearAt = Ice.Born + kIceWear;
            AresLog("[Sage] segment durci par %s, vie=%.0f / %.0f", bGame ? "le jeu" : "le GS", Section->Life, Section->MaximumLife);
        }
        if (Ice.bHard && Now >= Ice.WearAt)
        {
            Ice.WearAt = Now + 1000;
            const float Wear = 800.f / ((kIceTime - kIceWear) / 1000.f);
            if (Section->Life >= Ice.Life && Section->Life > 1.f) // le jeu ne l'use pas
                SetLife(Section, max(1.f, Section->Life - Wear));
            Ice.Life = Section->Life;
        }
        if (Section->Life <= 0.f || Age > kIceTime)
        {
            AresLog("[Sage] segment detruit (%s)", Age > kIceTime ? "fin" : "casse");
            Ice.BrokenAt = Now;
            Actor->FlushNetDormancy();
            CallSimple(Actor, "DoDestroy");
        }
        ++i;
    }
}

// SpawnWall : tous les parametres d'entree par leur nom.
static void RaiseWall(AActor* Wall)
{
    UFunction* Function = Wall->Class->FindFunction("SpawnWall");
    if (!Function)
        return;
    alignas(16) uint8 Parms[0x300] = {};
    for (UField* Field = Function->Children; Field; Field = Field->Next)
    {
        const std::string Type = Field->Class->GetName();
        if (Type.find("Property") == std::string::npos)
            continue;
        UProperty* Property = (UProperty*)Field;
        if (!(Property->PropertyFlags & 0x80) || Property->Offset + 0x30 > (int)sizeof(Parms)) // CPF_Parm
            continue;
        if (Type == "BoolProperty")
            Parms[Property->Offset] = 1; // SpawnLeft, SpawnRight
        else if (Type == "StructProperty" && Property->ElementSize == 0x30) // VisualTransform : identite
        {
            float* Values = (float*)(Parms + Property->Offset);
            Values[3] = 1.f;
            Values[8] = Values[9] = Values[10] = 1.f;
        }
    }
    Wall->ProcessEvent(Function, Parms);
}

// --- Objets ------------------------------------------------------------------------------------
static void AddSageObject(AActor* Actor, char Kind)
{
    for (const FSageObject& Known : SageObjects)
        if (Known.Actor.Object == Actor && Known.Actor.Index == Actor->Index)
            return;
    const FVector At = Actor->K2_GetActorLocation();
    if (!Actor->Instigator)
        Actor->Instigator = ThrowerOf(Actor->Class->GetName(), At);
    Actor->bAlwaysRelevant = true;
    if (Kind == 'Z')
    {
        Actor->SetReplicates(true);
        Actor->FlushNetDormancy();
        Actor->ForceNetUpdate();
    }
    AresLog("[Sage] %c %s en (%.0f %.0f %.0f), lanceur=%s", Kind, Actor->GetName().c_str(), At.X, At.Y, At.Z, NameOf(Actor->Instigator).c_str());
    SageObjects.push_back({ FKept(Actor), Kind, At, GetTickCount64() });
}

static void FindSageObjects()
{
    static uint64 Next = 0;
    if (GetTickCount64() < Next)
        return;
    Next = GetTickCount64() + 50;
    static std::unordered_map<UClass*, char> Kinds;
    auto Look = [&](AActor* Actor) {
        auto It = Kinds.find(Actor->Class);
        if (It == Kinds.end())
        {
            const std::string Class = Actor->Class->GetName();
            const char Kind = Class.find("Thorne_E_Wall_Segment") != std::string::npos ? 'S' : Class.find("GameObject_Thorne_E_Wall") == 0 ? 'M' : Class.find("Patch_Thorne_4") == 0 ? 'Z' : Class.find("Projectile_Thorne_4") == 0 ? 'P' : 0;
            It = Kinds.emplace(Actor->Class, Kind).first;
        }
        if (!It->second || Actor->bActorIsBeingDestroyed || Actor->GetName().find("Default__") == 0)
            return;
        if (It->second == 'S')
            AddIce(Actor);
        else
            AddSageObject(Actor, It->second);
    };
    for (AGameObject* Actor : GetObjectsOfClass<AGameObject>())
        Look(Actor);
    for (ACellularPatch* Actor : GetObjectsOfClass<ACellularPatch>())
        Look(Actor);
    for (AProjectile* Actor : GetObjectsOfClass<AProjectile>())
        Look(Actor);
}

// Pas sur les cristaux : le jeu ne sait plus qui est dans la zone, le GS joue donc le bruit.
static void CrunchStep(AShooterCharacter* Character, float Speed)
{
    static std::unordered_map<AShooterCharacter*, uint64> Next;
    const uint64 Now = GetTickCount64();
    if (Speed < 100.f || Now < Next[Character])
        return;
    Next[Character] = Now + 400;
    UClass* Effect = ClassNamed("FXC_Thorne_4_SlowFieldFootsteps_Production_C");
    if (!Effect || !Effect->Outer)
        return;
    const std::string Path = Effect->Outer->Name.GetRawString();
    SendPawnEffect(Character, std::wstring(Path.begin(), Path.end()), nullptr, nullptr);
}

static void SlowBots(const FSageObject& Zone)
{
    const uint64 Now = GetTickCount64(), Age = Now - Zone.Born;
    if (Age < 300 || Age > 7000)
        return;
    const float Radius = min(kSlowRadius, 120.f + (Age - 300) * 0.8f); // 8 m par seconde
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn || Bot.bDead)
            continue;
        const FVector At = Bot.Pawn->K2_GetActorLocation();
        const float Feet = At.Z - Bot.HalfHeight - Zone.At.Z;
        if (Distance2D(At, Zone.At) > Radius || Feet < -120.f || Feet > 120.f)
            continue;
        if (Now >= Bot.SlowedUntil)
            AresLog("[Sage] bot %d ralenti", Bot.Index);
        Bot.SlowedUntil = Now + 150;
        if (Bot.Pawn->CharacterMovement)
            CrunchStep(Bot.Pawn, Distance2D(Bot.Pawn->CharacterMovement->Velocity, FVector(0.f, 0.f, 0.f)));
    }
}

// Le jeu ne calcule plus les cases de la zone : le GS dit au blueprint qui est dedans.
static void SlowPlayers(FSageObject& Zone, AActor* Actor)
{
    const uint64 Age = GetTickCount64() - Zone.Born;
    const float Radius = min(kSlowRadius, 120.f + max(0.f, (float)Age - 300.f) * 0.8f);
    for (AShooterPlayerController* PC : GetPlayers())
    {
        AShooterCharacter* Character = PC->CachedShooterCharacter;
        const FVector At = Character->K2_GetActorLocation();
        const bool bIn = Age > 300 && Age < 6700 && !IsPlayerDead(PC) && Distance2D(At, Zone.At) < Radius && fabsf(At.Z - 90.f - Zone.At.Z) < 120.f;
        if (bIn && Character->CharacterMovement)
            CrunchStep(Character, Distance2D(Character->CharacterMovement->Velocity, FVector(0.f, 0.f, 0.f)));
        auto It = std::find(Zone.Slowed.begin(), Zone.Slowed.end(), Character);
        if (bIn == (It != Zone.Slowed.end()))
            continue;
        if (bIn)
            Zone.Slowed.push_back(Character);
        else
            Zone.Slowed.erase(It);
        AresLog("[Sage] joueur %s", bIn ? "ralenti" : "sorti de la zone");
        CallWith(Actor, bIn ? "SlowCharacter" : "RemoveSlow", Character);
    }
}

static void TickSageObjects()
{
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < SageObjects.size();)
    {
        FSageObject& Object = SageObjects[i];
        AActor* Actor = Object.Actor.Actor();
        if (Object.Kind == 'P')
        {
            if (Actor && Now - Object.Born < 8000)
            {
                Object.At = Actor->K2_GetActorLocation();
                ++i;
                continue;
            }
            // Tombe : la zone doit exister, sinon le GS la pose.
            const FVector At = Object.At;
            const uint64 Born = Object.Born;
            bool bThere = false;
            for (const FSageObject& Other : SageObjects)
                bThere |= Other.Kind == 'Z' && Other.Born + 50 >= Born && Distance2D(Other.At, At) < 500.f;
            if (!Object.GoneAt)
            {
                Object.GoneAt = Now;
                for (auto& Pair : Sages)
                    Pair.second.ScanUntil = max(Pair.second.ScanUntil, Now + 1000);
            }
            if (!bThere && Now - Object.GoneAt < 400) // celle du jeu arrive un peu apres
            {
                ++i;
                continue;
            }
            SageObjects.erase(SageObjects.begin() + i);
            AresLog("[Sage] orbe tombee, zone creee par %s", bThere ? "le jeu" : "le GS");
            FVector Floor;
            if (!bThere && IsSane(At) && FindFloor(FVector(At.X, At.Y, At.Z - 40.f), nullptr, nullptr, Floor))
                SpawnForSova("Patch_Thorne_4_SlowField_Production_C", Floor, nullptr);
            for (auto& Pair : Sages)
                Pair.second.ScanUntil = max(Pair.second.ScanUntil, Now + 1000);
            continue;
        }
        if (Actor && Object.Kind == 'Z')
        {
            SlowBots(Object);
            SlowPlayers(Object, Actor);
            if (Now - Object.Born > 8500) // 7 s dans le jeu
            {
                Actor->K2_DestroyActor();
                Actor = nullptr;
            }
        }
        if (!Actor)
            SageObjects.erase(SageObjects.begin() + i);
        else
            ++i;
    }
}

// --- Soins -------------------------------------------------------------------------------------
static void StartMend(AShooterPlayerController* PC, float Amount, float Seconds)
{
    UDamageSectionComponent* Health = GetSection(PC->CachedShooterCharacter, EDamageSectionType::Health);
    if (!Health)
        return;
    const uint64 Now = GetTickCount64();
    FMend Mend{ PC, Amount, Seconds, Now, Now };
    Mend.LastLife = Health->Life;
    Mends.push_back(Mend);
    AresLog("[Sage] soin: %.0f points en %.0f s, vie=%.0f", Amount, Seconds, Health->Life);
}

static void TickMends()
{
    const uint64 Now = GetTickCount64();
    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    for (size_t i = 0; i < Mends.size();)
    {
        FMend& Mend = Mends[i];
        const bool bHere = std::find(Players.begin(), Players.end(), Mend.PC) != Players.end() && !IsPlayerDead(Mend.PC);
        UDamageSectionComponent* Health = bHere ? GetSection(Mend.PC->CachedShooterCharacter, EDamageSectionType::Health) : nullptr;
        if (!Health || Mend.Done >= Mend.Amount - 0.01f)
        {
            AresLog("[Sage] soin fini: %.0f points, dont %.0f par le jeu", Mend.Done, Mend.Game);
            Mends.erase(Mends.begin() + i);
            continue;
        }
        if (Now - Mend.LastAt < 250)
        {
            ++i;
            continue;
        }
        const float Due = min(Mend.Amount - Mend.Done, (Now - Mend.LastAt) * Mend.Amount / (Mend.Seconds * 1000.f));
        Mend.LastAt = Now;
        Mend.Done += Due;
        const float Gained = max(0.f, Health->Life - Mend.LastLife); // deja donne par le blueprint
        Mend.Game += Gained;
        Mend.Spare = min(Mend.Spare + Gained, 15.f);
        const float Used = min(Mend.Spare, Due);
        Mend.Spare -= Used;
        if (Due > Used && Health->Life < Health->MaximumLife)
        {
            SetLife(Health, min(Health->MaximumLife, Health->Life + Due - Used));
            Mend.PC->CachedShooterCharacter->ForceNetUpdate();
        }
        Mend.LastLife = Health->Life;
        ++i;
    }
}

static AShooterPlayerController* HurtAlly(AShooterPlayerController* PC) // autre joueur vise, blesse
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    const FVector Eye = EyeOf(Character), Way = LookOf(PC->GetControlRotation());
    AShooterPlayerController* Best = nullptr;
    float BestFront = 0.94f; // un peu plus de 15 degres
    for (AShooterPlayerController* Other : GetPlayers())
    {
        if (Other == PC || IsPlayerDead(Other))
            continue;
        const FVector At = Other->CachedShooterCharacter->K2_GetActorLocation();
        const float Distance = max(1.f, Distance3D(Eye, At));
        const float Front = ((At.X - Eye.X) * Way.X + (At.Y - Eye.Y) * Way.Y + (At.Z - Eye.Z) * Way.Z) / Distance;
        if (Front < BestFront || !IsClear(Eye, At, Character, Other->CachedShooterCharacter))
            continue;
        Best = Other;
        BestFront = Front;
    }
    return Best;
}

// --- Etats des sorts -----------------------------------------------------------------------------
static void AimWall(AShooterPlayerController* PC, FSage& Sage) // ou poser le mur si le jeu ne le fait pas
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    const FVector Eye = EyeOf(Character), Way = LookOf(PC->GetControlRotation());
    Sage.WallYaw = PC->GetControlRotation().Yaw + Sage.Turned;
    Sage.WallSpot = Character->K2_GetActorLocation();
    Sage.WallSpot.Z -= 90.f;
    for (float Reach = 1000.f; Reach >= 100.f; Reach -= 50.f)
    {
        const FVector At(Eye.X + Way.X * Reach, Eye.Y + Way.Y * Reach, Eye.Z + Way.Z * Reach);
        FVector Floor;
        if (IsClear(Eye, At, Character, nullptr) && FindFloor(FVector(At.X, At.Y, At.Z - 90.f), Character, nullptr, Floor))
        {
            Sage.WallSpot = Floor;
            return;
        }
    }
}

static void HandleSageEvent(const FSovaEvent& Event)
{
    AAresEquippable* Item = (AAresEquippable*)Event.Item.Actor();
    if (!Item)
        return;
    const std::string Name = Item->GetName();
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (!OwnsItem(PC->CachedShooterCharacter, Item))
            continue;
        FSage& Sage = Sages[PC];
        static int Lines = 0;
        if (Lines++ < 500)
            AresLog("[Sage] %s: %s", Name.c_str(), Event.State.c_str());
        if (IsPlayerDead(PC))
            return;
        const bool bWall = Name.find("Ability_Thorne_E") == 0, bHeal = Name.find("Ability_Thorne_Q") == 0;
        if (Name.find("Ability_Thorne_4") == 0)
        {
            if (Event.State.find("ThrowState") != std::string::npos)
                Sage.ScanUntil = max(Sage.ScanUntil, Event.At + 9000);
        }
        else if ((bWall || bHeal) && Event.State.find("ConsumeResource") != std::string::npos)
        {
            Sage.SpendAt = Event.At + 200;
            Sage.SpendItem = bWall ? "Ability_Thorne_E" : "Ability_Thorne_Q";
            Sage.Before = Sage.Charges[bWall ? 0 : 1];
        }
        else if (bWall && Event.State == "SpawnActorState")
        {
            Sage.ScanUntil = max(Sage.ScanUntil, Event.At + 5000);
            Sage.WallFrom = Event.At;
            Sage.WallAt = Event.At + 500;
            if (Sage.WallSpot.X == 0.f && Sage.WallSpot.Y == 0.f)
                AimWall(PC, Sage);
        }
        else if (bWall && Event.State == "WaitForConfirmedRotation")
            AimWall(PC, Sage);
        else if (bHeal && Event.State == "HealSelf_StateComponent")
        {
            StartMend(PC, 60.f, 10.f);
            Sage.ReadyAt = Event.At + 47000;
        }
        else if (bHeal && Event.State == "ApplyBuffToTargetsState")
        {
            if (AShooterPlayerController* Ally = HurtAlly(PC))
                StartMend(Ally, 100.f, 5.f);
            Sage.ReadyAt = Event.At + 47000;
        }
        else if (Name.find("Ability_Thorne_X") == 0 && Event.State == "ConsumeResourcesState")
            SpendOmenUltimate(PC);
        return;
    }
}

static void TickSageAbilities(AShooterPlayerController* PC, FSage& Sage)
{
    const uint64 Now = GetTickCount64();
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    static const char* const Names[2] = { "Ability_Thorne_E", "Ability_Thorne_Q" };
    AAresEquippable* Wall = FindAbility(Character, Names[0]);
    UResourceComponent* Heal = ChargesOf(FindAbility(Character, Names[1]));

    if (Sage.SpendAt && Now >= Sage.SpendAt)
    {
        Sage.SpendAt = 0;
        UResourceComponent* Charges = Sage.SpendItem == Names[0] ? ChargesOf(Wall) : Heal;
        const bool bGame = !Charges || Charges->AuthResourceAmount < Sage.Before;
        if (!bGame && Sage.Before > 0)
            SetCharges(Charges, Sage.Before - 1);
        AresLog("[Sage] %s: charge depensee par %s, reste %d", Sage.SpendItem.c_str(), bGame ? "le jeu" : "le GS", Charges ? Charges->AuthResourceAmount : -1);
    }
    if (!Sage.SpendAt)
        for (int i = 0; i < 2; i++)
            if (UResourceComponent* Charges = i ? Heal : ChargesOf(Wall))
                Sage.Charges[i] = Charges->AuthResourceAmount;
    if (Sage.ReadyAt && Heal && Heal->AuthResourceAmount > 0 && !Sage.SpendAt && Now + 45000 > Sage.ReadyAt)
    {
        AresLog("[Sage] soin de nouveau pret (par le jeu)");
        Sage.ReadyAt = 0;
    }
    if (Sage.ReadyAt && Now >= Sage.ReadyAt)
    {
        Sage.ReadyAt = 0;
        if (Heal)
            SetCharges(Heal, 1);
        AresLog("[Sage] soin de nouveau pret (par le GS)");
    }

    if (const FRotator* Turned = Wall && Character->Inventory->CurrentEquippable == Wall ? ValueOf<FRotator>(Wall, "CurrentWallRotation") : nullptr)
        if (!Sage.WallAt)
            Sage.Turned = Turned->Yaw;
    if (Sage.WallAt && Now >= Sage.WallAt)
    {
        Sage.WallAt = 0;
        AActor* Base = nullptr;
        for (const FSageObject& Object : SageObjects)
            if (Object.Kind == 'M' && Object.Born + 100 >= Sage.WallFrom)
                Base = Object.Actor.Actor();
        const bool bGame = Base != nullptr;
        if (!Base)
        {
            Base = SpawnForSova("GameObject_Thorne_E_Wall_Fortifying_C", Sage.WallSpot, nullptr);
            if (Base)
                Base->K2_SetActorLocationAndRotation(Sage.WallSpot, FRotator(0.f, Sage.WallYaw, 0.f), false, nullptr, true);
        }
        int Segments = 0;
        for (const FIce& Ice : IceWall)
            Segments += Ice.Born + 100 >= Sage.WallFrom;
        AresLog("[Sage] mur cree par %s, %d segments", bGame ? "le jeu" : "le GS", Segments);
        if (Base && !Segments)
        {
            RaiseWall(Base);
            Sage.ScanUntil = Now + 3000;
        }
        Sage.WallSpot = FVector(0.f, 0.f, 0.f);
        Sage.Turned = 0.f;
    }

    UltimateUsed[PC] = false; // sorti sans personne a ranimer : les points restent
}

static void TickSage()
{
    const std::vector<FSovaEvent> Events = std::move(SageEvents);
    SageEvents.clear();
    for (const FSovaEvent& Event : Events)
        HandleSageEvent(Event);

    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    for (auto It = Sages.begin(); It != Sages.end();) // joueur parti : pointeur perime
        It = std::find(Players.begin(), Players.end(), It->first) == Players.end() ? Sages.erase(It) : std::next(It);
    bool bScan = false;
    for (AShooterPlayerController* PC : Players)
        if (IsSage(PC->CachedShooterCharacter))
            bScan |= GetTickCount64() < Sages[PC].ScanUntil;
    if (bScan)
        FindSageObjects();
    for (AShooterPlayerController* PC : Players)
        if (IsSage(PC->CachedShooterCharacter))
            TickSageAbilities(PC, Sages[PC]);
    TickSageObjects();
    TickIce();
    TickMends();
}

static void ResetSage(bool bNewRound) // debut de manche, ou erreur
{
    if (bNewRound)
    {
        for (const FIce& Ice : IceWall)
            if (AActor* Actor = Ice.Actor.Actor())
                Actor->K2_DestroyActor();
        for (const FSageObject& Object : SageObjects)
            if (AActor* Actor = Object.Actor.Actor())
                Actor->K2_DestroyActor();
    }
    IceWall.clear();
    SageObjects.clear();
    SageEvents.clear();
    Mends.clear();
    Sages.clear();
}

// --- Client : dessin de la zone et fissures du mur ------------------------------------------------
static UObject* ZoneEffect() // cristaux au sol
{
    static FKept Known;
    if (UObject* Found = Known.Get())
        return Found;
    for (UParticleSystem* System : GetObjectsOfClass<UParticleSystem>())
        if (System->GetName() == "Thorne_4_3P_SlowZone")
        {
            Known = FKept(System);
            return System;
        }
    return nullptr;
}

static void DrawZone(const FVector& Where, AActor* Ignored)
{
    UObject* Template = ZoneEffect();
    const uint64 Now = GetTickCount64();
    FClientFire Zone;
    Zone.Fire = FKept(Template);
    Zone.Radius = kSlowRadius;
    Zone.Until = Now + 6800;
    FVector Center = Where, Floor;
    if (FindFloor(FVector(Where.X, Where.Y, Where.Z - 50.f), Ignored, nullptr, Floor))
        Center = Floor;
    Zone.Center = Center;
    const float Cell = 190.f;
    for (int A = -2; A <= 2; A++)
        for (int B = -2; B <= 2; B++)
        {
            const float X = A * Cell, Y = B * Cell, Length = sqrtf(X * X + Y * Y);
            if (Length > 400.f || !FindFloor(FVector(Center.X + X, Center.Y + Y, Center.Z), Ignored, nullptr, Floor) || fabsf(Floor.Z - Center.Z) > 130.f)
                continue;
            if (Length > 1.f && !IsClear(FVector(Center.X, Center.Y, Center.Z + 60.f), FVector(Floor.X, Floor.Y, max(Center.Z, Floor.Z) + 50.f), Ignored, nullptr))
                continue; // derriere un mur
            Zone.Cells.push_back({ FVector(Center.X + X, Center.Y + Y, Floor.Z), Now + (uint64)(Length / 0.8f), false });
        }
    AresLog("[Sage] zone dessinee: %d cases, effet=%s, en (%.0f %.0f %.0f)", (int)Zone.Cells.size(), NameOf(Template).c_str(), Center.X, Center.Y, Center.Z);
    ClientFireList.push_back(Zone);
}

static void ClientSageUnsafe()
{
    struct FView { FKept Actor; float Life; };
    struct FOrb { FKept Actor; FVector At; uint64 GoneAt = 0; };
    static std::vector<FView> Segments;
    static std::vector<FKept> Zones;
    static std::vector<FOrb> Orbs;
    static uint64 Next = 0, NextList = 0, DrawnAt = 0;
    const uint64 Now = GetTickCount64();
    if (Now < Next || !UWorld::GetWorld())
        return;
    Next = Now + 50;

    for (ACellularPatch* Patch : GetObjectsOfClass<ACellularPatch>())
    {
        if (Patch->bActorIsBeingDestroyed || Patch->GetName().find("Patch_Thorne_4") != 0)
            continue;
        bool bKnown = false;
        for (const FKept& Known : Zones)
            bKnown |= Known.Object == Patch && Known.Index == Patch->Index;
        if (bKnown)
            continue;
        if (Zones.size() > 50)
            Zones.erase(Zones.begin());
        Zones.push_back(FKept(Patch));
        if (Now - DrawnAt < 600) // deja dessinee : meme orbe
            continue;
        DrawnAt = Now;
        DrawZone(Patch->K2_GetActorLocation(), Patch);
    }
    for (AProjectile* Projectile : GetObjectsOfClass<AProjectile>())
    {
        if (Projectile->bActorIsBeingDestroyed || Projectile->GetName().find("Projectile_Thorne_4") != 0)
            continue;
        const FVector At = Projectile->K2_GetActorLocation();
        bool bKnown = false;
        for (FOrb& Orb : Orbs)
            if (Orb.Actor.Object == Projectile && Orb.Actor.Index == Projectile->Index)
            {
                bKnown = true;
                Orb.At = At;
            }
        if (!bKnown)
            Orbs.push_back({ FKept(Projectile), At });
    }
    for (size_t i = 0; i < Orbs.size();) // la zone n'est pas arrivee chez le client : dessinee ou l'orbe est tombee
    {
        FOrb& Orb = Orbs[i];
        if (Orb.Actor.Actor())
        {
            ++i;
            continue;
        }
        if (!Orb.GoneAt)
            Orb.GoneAt = Now;
        if (Now - Orb.GoneAt < 900)
        {
            ++i;
            continue;
        }
        if (Now - DrawnAt > 1200 && IsSane(Orb.At))
        {
            AresLog("[Sage] zone pas recue du serveur");
            DrawnAt = Now;
            DrawZone(FVector(Orb.At.X, Orb.At.Y, Orb.At.Z + 20.f), nullptr);
        }
        Orbs.erase(Orbs.begin() + i);
    }

    if (Now >= NextList)
    {
        NextList = Now + 500;
        for (AGameObject* Actor : GetObjectsOfClass<AGameObject>())
        {
            if (Actor->bActorIsBeingDestroyed || Actor->GetName().find("GameObject_Thorne_E_Wall_Segment") != 0)
                continue;
            bool bKnown = false;
            for (const FView& View : Segments)
                bKnown |= View.Actor.Object == Actor && View.Actor.Index == Actor->Index;
            UDamageSectionComponent* Section = bKnown ? nullptr : IceLife(Actor);
            if (Section)
                Segments.push_back({ FKept(Actor), Section->Life });
        }
    }
    for (size_t i = 0; i < Segments.size();)
    {
        AActor* Actor = Segments[i].Actor.Actor();
        UDamageSectionComponent* Section = Actor ? IceLife(Actor) : nullptr;
        if (!Section)
        {
            Segments.erase(Segments.begin() + i);
            continue;
        }
        if (Section->Life != Segments[i].Life)
        {
            static int Lines = 0;
            if (Lines++ < 60)
                AresLog("[Sage] segment chez le client: vie %.0f -> %.0f / %.0f", Segments[i].Life, Section->Life, Section->MaximumLife);
            Segments[i].Life = Section->Life;
            CallSimple(Actor, "RespondToDamage"); // fissures
        }
        ++i;
    }
}

static void ClientSage() // MatchFlow.cpp
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(ClientSageUnsafe))
    {
        bBroken = true;
        AresLog("[Sage] ERREUR : dessin de la zone et du mur coupes");
    }
}