#include <drogon/drogon.h>
#include <json/json.h>

using namespace drogon;

int main() {
  app().loadConfigFile("config.dev.json");

  app().registerHandler(
      "/health",
      [](HttpRequestPtr req) -> Task<HttpResponsePtr> {
        Json::Value body;
        body["service"] = "wallet-engine";

        try {
          auto db = app().getDbClient("primary");
          auto pgRes = co_await db->execSqlCoro("SELECT 1 AS ok;");
          body["postgres"] = (pgRes.size() == 1) ? "up" : "error";
        } catch (const std::exception &e) {
          body["postgres"] = e.what();
        }

        try {
          auto redis = app().getRedisClient("default");
          auto redisRes = co_await redis->execCommandCoro("PING");
          body["redis"] = redisRes.asString();
        } catch (const std::exception &e) {
          body["redis"] = e.what();
        }

        auto resp = HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(k200OK);
        co_return resp;
      },
      {Get});

  LOG_INFO << "Wallet engine listening on http://0.0.0.0:8080";
  app().run();
  return 0;
}
