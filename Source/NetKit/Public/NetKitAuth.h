#pragma once

#include "CoreMinimal.h"

struct FNetKitHttpRequest;

/**
 * How an HTTP request is signed. Set on FNetKitHttpClient::SetAuth; applied to every request with
 * bAuthenticated = true, on every attempt (so a renewed token is used by the retries).
 *
 * Refresh: on a 401, if CanRefresh(), the client calls Refresh once (even if several requests failed together),
 * then repeats each of them once with the new credentials.
 */
class NETKIT_API INetKitAuth
{
public:
	virtual ~INetKitAuth() = default;

	// Adds the credentials (headers, or a query parameter in Path).
	virtual void Apply(FNetKitHttpRequest& Request) const = 0;

	virtual bool CanRefresh() const { return false; }
	// Game thread. Call OnDone(true) once new credentials are in place, false if the session is gone.
	virtual void Refresh(TFunction<void(bool /*bRenewed*/)> OnDone) { OnDone(false); }
};

// Authorization: Bearer <token>. Nothing is added while the token is empty.
class NETKIT_API FNetKitBearerAuth : public INetKitAuth, public TSharedFromThis<FNetKitBearerAuth>
{
public:
	// Gets a new token (e.g. with an OAuth refresh token) and calls Done with it; empty = failed.
	using FRefresher = TFunction<void(TFunction<void(const FString& /*NewToken*/)> /*Done*/)>;

	explicit FNetKitBearerAuth(const FString& InToken = FString()) : Token(InToken) {}

	void SetToken(const FString& InToken) { Token = InToken; }
	const FString& GetToken() const { return Token; }

	// Without a refresher a 401 is simply returned.
	void SetRefresher(FRefresher InRefresher) { Refresher = MoveTemp(InRefresher); }

	virtual void Apply(FNetKitHttpRequest& Request) const override;
	virtual bool CanRefresh() const override { return (bool)Refresher; }
	virtual void Refresh(TFunction<void(bool)> OnDone) override;

private:
	FString Token;
	FRefresher Refresher;
};

// A fixed key in a header (X-Api-Key: ...) or in the query (?api_key=...).
// Prefer the header: query strings end up in server and proxy logs.
class NETKIT_API FNetKitApiKeyAuth : public INetKitAuth
{
public:
	FNetKitApiKeyAuth(const FString& InName, const FString& InKey, bool bInQuery = false)
		: Name(InName), Key(InKey), bQuery(bInQuery) {}

	virtual void Apply(FNetKitHttpRequest& Request) const override;

private:
	FString Name;
	FString Key;
	bool bQuery = false;
};

// Authorization: Basic base64(user:password).
class NETKIT_API FNetKitBasicAuth : public INetKitAuth
{
public:
	FNetKitBasicAuth(const FString& User, const FString& Password);

	virtual void Apply(FNetKitHttpRequest& Request) const override;

private:
	// Kept already encoded: the password itself is not stored.
	FString HeaderValue;
};
