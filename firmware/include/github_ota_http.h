#pragma once
class WebServer;
namespace GithubOta {
void bind(WebServer& server, bool (*authenticate)());
void discardIncomplete();
const char* identity();
const char* versionTag();
}
