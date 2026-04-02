#include "RedwebSocketComponent.h"
#include "RedwebSocketWorker.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "GenericPlatform/GenericPlatformHttp.h"

URedwebSocketComponent::URedwebSocketComponent(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
    , ServerUrl(TEXT("ws://127.0.0.1:3000"))
    , RoutePath(TEXT("/chat"))
    , bAutoConnect(true)
    , bAutoReconnect(true)
    , ReconnectDelaySeconds(2.0f)
    , HeartbeatIntervalSeconds(15.0f)
    , HeartbeatMessage(TEXT("{\"type\":\"ping\"}"))
    , Worker(NULL)
    , bIntentionalDisconnect(false)
{
    PrimaryComponentTick.bCanEverTick = false;
}

void URedwebSocketComponent::BeginPlay()
{
    Super::BeginPlay();

    if (bAutoConnect)
    {
        Connect();
    }
}

void URedwebSocketComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    StopHeartbeat();
    bIntentionalDisconnect = true;
    StopWorker();
    Super::EndPlay(EndPlayReason);
}

void URedwebSocketComponent::Connect()
{
    bIntentionalDisconnect = false;

    if (GetWorld())
    {
        GetWorld()->GetTimerManager().ClearTimer(ReconnectTimerHandle);
    }

    StartWorker();
}

void URedwebSocketComponent::Disconnect()
{
    bIntentionalDisconnect = true;
    StopHeartbeat();
    StopWorker();
}

bool URedwebSocketComponent::SendRaw(const FString& Message)
{
    return Worker ? Worker->EnqueueMessage(Message) : false;
}

bool URedwebSocketComponent::SendJson(const FString& JsonPayload, const FString& Type)
{
    if (Type.IsEmpty())
    {
        return SendRaw(JsonPayload);
    }

    TSharedPtr<FJsonObject> Obj;
    TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonPayload);
    if (!FJsonSerializer::Deserialize(Reader, Obj) || !Obj.IsValid())
    {
        Obj = MakeShareable(new FJsonObject());
        Obj->SetStringField(TEXT("data"), JsonPayload);
    }

    Obj->SetStringField(TEXT("type"), Type);

    FString Out;
    TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
    FJsonSerializer::Serialize(Obj.ToSharedRef(), Writer);
    return SendRaw(Out);
}

bool URedwebSocketComponent::SendTypedFields(const FString& Type, const TArray<FRedwebKeyValue>& Fields)
{
    return SendRaw(BuildJsonFromFields(Type, Fields));
}

bool URedwebSocketComponent::IsConnected() const
{
    return Worker ? Worker->IsConnected() : false;
}

void URedwebSocketComponent::HandleWorkerConnected()
{
    OnConnected.Broadcast();
    StartHeartbeat();
}

void URedwebSocketComponent::HandleWorkerDisconnected(bool bShouldAttemptReconnect)
{
    StopHeartbeat();
    OnDisconnected.Broadcast();

    if (bShouldAttemptReconnect && !bIntentionalDisconnect)
    {
        ScheduleReconnect();
    }
}

void URedwebSocketComponent::HandleWorkerError(const FString& Error, bool bShouldAttemptReconnect)
{
    OnError.Broadcast(Error);

    if (bShouldAttemptReconnect && !bIntentionalDisconnect)
    {
        ScheduleReconnect();
    }
}

void URedwebSocketComponent::HandleWorkerMessage(const FString& Message)
{
    OnRawMessage.Broadcast(Message);

    FString Type;
    FString PayloadJson;
    if (ExtractTypedPayload(Message, Type, PayloadJson))
    {
        OnTypedMessage.Broadcast(Type, PayloadJson);
    }
}

void URedwebSocketComponent::SendHeartbeat()
{
    if (!HeartbeatMessage.IsEmpty())
    {
        SendRaw(HeartbeatMessage);
    }
}

FString URedwebSocketComponent::BuildFullUrl() const
{
    FString Base = ServerUrl;
    while (Base.EndsWith(TEXT("/")))
    {
        Base = Base.LeftChop(1);
    }

    FString Path = RoutePath;
    if (!Path.StartsWith(TEXT("/")))
    {
        Path = TEXT("/") + Path;
    }

    FString Url = Base + Path;

    if (QueryParams.Num() > 0)
    {
        TArray<FString> Pairs;
        for (int32 i = 0; i < QueryParams.Num(); ++i)
        {
            if (!QueryParams[i].Key.IsEmpty())
            {
                Pairs.Add(FGenericPlatformHttp::UrlEncode(QueryParams[i].Key) + TEXT("=") + FGenericPlatformHttp::UrlEncode(QueryParams[i].Value));
            }
        }
        if (Pairs.Num() > 0)
        {
            Url += TEXT("?") + FString::Join(Pairs, TEXT("&"));
        }
    }

    return Url;
}

void URedwebSocketComponent::StartWorker()
{
    StopWorker();
    Worker = new FRedwebSocketWorker(this, BuildFullUrl());
    if (Worker == NULL || !Worker->Start())
    {
        delete Worker;
        Worker = NULL;
        OnError.Broadcast(TEXT("Failed creating background socket worker."));
    }
}

void URedwebSocketComponent::StopWorker()
{
    if (Worker)
    {
        Worker->StopWorker();
        delete Worker;
        Worker = NULL;
    }
}

void URedwebSocketComponent::ScheduleReconnect()
{
    if (!bAutoReconnect || !GetWorld())
    {
        return;
    }

    GetWorld()->GetTimerManager().ClearTimer(ReconnectTimerHandle);
    GetWorld()->GetTimerManager().SetTimer(
        ReconnectTimerHandle,
        this,
        &URedwebSocketComponent::Connect,
        ReconnectDelaySeconds > 0.1f ? ReconnectDelaySeconds : 0.1f,
        false
    );
}

void URedwebSocketComponent::StartHeartbeat()
{
    if (!GetWorld() || HeartbeatIntervalSeconds <= 0.f)
    {
        return;
    }

    GetWorld()->GetTimerManager().ClearTimer(HeartbeatTimerHandle);
    GetWorld()->GetTimerManager().SetTimer(
        HeartbeatTimerHandle,
        this,
        &URedwebSocketComponent::SendHeartbeat,
        HeartbeatIntervalSeconds,
        true
    );
}

void URedwebSocketComponent::StopHeartbeat()
{
    if (GetWorld())
    {
        GetWorld()->GetTimerManager().ClearTimer(HeartbeatTimerHandle);
    }
}

bool URedwebSocketComponent::ExtractTypedPayload(const FString& InMessage, FString& OutType, FString& OutPayloadJson)
{
    OutType.Empty();
    OutPayloadJson = InMessage;

    TSharedPtr<FJsonObject> Obj;
    TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(InMessage);
    if (!FJsonSerializer::Deserialize(Reader, Obj) || !Obj.IsValid())
    {
        return false;
    }

    if (!Obj->HasField(TEXT("type")))
    {
        return false;
    }

    OutType = Obj->GetStringField(TEXT("type"));
    Obj->RemoveField(TEXT("type"));

    OutPayloadJson.Empty();
    TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutPayloadJson);
    FJsonSerializer::Serialize(Obj.ToSharedRef(), Writer);
    return true;
}

FString URedwebSocketComponent::BuildJsonFromFields(const FString& Type, const TArray<FRedwebKeyValue>& Fields)
{
    TSharedPtr<FJsonObject> Obj = MakeShareable(new FJsonObject());
    if (!Type.IsEmpty())
    {
        Obj->SetStringField(TEXT("type"), Type);
    }

    for (int32 i = 0; i < Fields.Num(); ++i)
    {
        if (!Fields[i].Key.IsEmpty())
        {
            Obj->SetStringField(Fields[i].Key, Fields[i].Value);
        }
    }

    FString Json;
    TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
    FJsonSerializer::Serialize(Obj.ToSharedRef(), Writer);
    return Json;
}
