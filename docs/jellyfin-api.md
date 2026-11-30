# Jellyfin API coverage

## Contents

- [Summary](#summary)
- [Operations by tag](#operations-by-tag)
- [Operations](#operations)

Kinefin talks to Jellyfin 12.4 or later through the server's standard API ([architecture: server compatibility](architecture.md#server-compatibility)). This page lists every operation of the [Jellyfin 12.4 OpenAPI specification](https://api.jellyfin.org/openapi/stable/jellyfin-openapi-12.4.json) that is not deprecated, and whether Kinefin calls it. Kinefin calls none of the deprecated ones. The HLS transcoding routes are not part of the specification: Kinefin plays the transcoding URL the server returns and never builds one.

A change that starts or stops calling an operation updates its row in the same change.

| Status | Meaning |
| --- | --- |
| Used | Kinefin calls it |
| Possible addition | A client feature Kinefin does not have yet; not a commitment, the plans are in [TODO.md](../TODO.md) |
| Not needed | Kinefin covers the need another way, or the operation brings nothing to a movies and series client |
| Same as a used route | Another form of an operation Kinefin calls (a HEAD request, a path variant, the GET form of a POST) |
| Out of scope | Server administration, Live TV, music and books, which Kinefin leaves to the server's web interface or does not cover |

## Summary

| Status | Operations |
| --- | --- |
| Used | 98 |
| Possible addition | 33 |
| Not needed | 36 |
| Same as a used route | 30 |
| Out of scope | 155 |
| Total | 352 |

## Operations by tag

| Tag | Used | Possible addition | Not needed | Same as a used route | Out of scope |
| --- | --- | --- | --- | --- | --- |
| Audio | 0 | 0 | 0 | 0 | 6 |
| Authentication | 4 | 4 | 0 | 0 | 5 |
| Backup | 0 | 0 | 0 | 0 | 4 |
| Branding | 0 | 0 | 0 | 0 | 3 |
| Channel | 0 | 0 | 5 | 0 | 0 |
| Collection | 2 | 1 | 0 | 0 | 0 |
| Device | 0 | 0 | 0 | 0 | 5 |
| DisplayPreference | 1 | 0 | 1 | 0 | 0 |
| Environment | 0 | 0 | 0 | 0 | 5 |
| Filter | 2 | 0 | 0 | 0 | 0 |
| Genre | 1 | 0 | 1 | 0 | 0 |
| Image | 8 | 2 | 0 | 18 | 9 |
| InstantMix | 0 | 0 | 0 | 0 | 5 |
| ItemLookup | 3 | 3 | 1 | 0 | 4 |
| ItemUpdate | 1 | 1 | 0 | 0 | 1 |
| Library | 9 | 4 | 6 | 4 | 11 |
| LibraryStructure | 0 | 0 | 0 | 0 | 8 |
| LiveTv | 0 | 0 | 0 | 0 | 38 |
| Localization | 1 | 1 | 2 | 0 | 0 |
| Lyric | 0 | 0 | 0 | 0 | 6 |
| MediaInfo | 1 | 1 | 0 | 1 | 2 |
| MediaSegment | 1 | 0 | 0 | 0 | 0 |
| Movie | 1 | 0 | 0 | 0 | 0 |
| Person | 1 | 0 | 1 | 0 | 0 |
| Playlist | 6 | 5 | 0 | 0 | 0 |
| Plugin | 0 | 0 | 0 | 0 | 17 |
| RemoteImage | 3 | 0 | 0 | 0 | 0 |
| ScheduledTask | 0 | 0 | 0 | 0 | 5 |
| Search | 0 | 0 | 1 | 0 | 0 |
| Session | 8 | 5 | 4 | 1 | 0 |
| Show | 4 | 0 | 0 | 0 | 0 |
| Startup | 0 | 0 | 0 | 0 | 2 |
| Studio | 1 | 0 | 1 | 0 | 0 |
| Subtitle | 5 | 0 | 3 | 2 | 0 |
| Suggestion | 1 | 0 | 0 | 0 | 0 |
| SyncPlay | 21 | 0 | 1 | 0 | 0 |
| System | 2 | 1 | 3 | 0 | 13 |
| TrickPlay | 1 | 0 | 0 | 1 | 0 |
| User | 3 | 1 | 0 | 0 | 6 |
| UserData | 5 | 0 | 3 | 0 | 0 |
| UserView | 1 | 0 | 1 | 0 | 0 |
| Video | 1 | 4 | 0 | 3 | 0 |
| Year | 0 | 0 | 2 | 0 | 0 |

## Operations

| Method | Path | Tag | Status | Note |
| --- | --- | --- | --- | --- |
| GET | `/Audio/{itemId}/stream` | Audio | Out of scope | Music |
| HEAD | `/Audio/{itemId}/stream` | Audio | Out of scope | Music |
| GET | `/Audio/{itemId}/stream.{container}` | Audio | Out of scope | Music |
| HEAD | `/Audio/{itemId}/stream.{container}` | Audio | Out of scope | Music |
| GET | `/Audio/{itemId}/universal` | Audio | Out of scope | Music |
| HEAD | `/Audio/{itemId}/universal` | Audio | Out of scope | Music |
| GET | `/Auth/Keys` | Authentication | Out of scope | Server administration: API keys |
| POST | `/Auth/Keys` | Authentication | Out of scope | Server administration: API keys |
| DELETE | `/Auth/Keys/{key}` | Authentication | Out of scope | Server administration: API keys |
| GET | `/Auth/PasswordResetProviders` | Authentication | Out of scope | Server administration: users |
| GET | `/Auth/Providers` | Authentication | Out of scope | Server administration: users |
| POST | `/QuickConnect/Authorize` | Authentication | Possible addition | Approve another device's Quick Connect code |
| GET | `/QuickConnect/Connect` | Authentication | Used |  |
| GET | `/QuickConnect/Enabled` | Authentication | Possible addition | Hide Quick Connect when the server has it off |
| POST | `/QuickConnect/Initiate` | Authentication | Used |  |
| POST | `/Users/AuthenticateByName` | Authentication | Used |  |
| POST | `/Users/AuthenticateWithQuickConnect` | Authentication | Used |  |
| POST | `/Users/ForgotPassword` | Authentication | Possible addition | Forgot password on the sign-in page |
| POST | `/Users/ForgotPassword/Pin` | Authentication | Possible addition | Forgot password on the sign-in page |
| GET | `/Backup` | Backup | Out of scope | Server administration: backups |
| POST | `/Backup/Create` | Backup | Out of scope | Server administration: backups |
| GET | `/Backup/Manifest` | Backup | Out of scope | Server administration: backups |
| POST | `/Backup/Restore` | Backup | Out of scope | Server administration: backups |
| GET | `/Branding/Configuration` | Branding | Out of scope | Server administration: branding |
| GET | `/Branding/Css` | Branding | Out of scope | Server administration: branding |
| GET | `/Branding/Css.css` | Branding | Out of scope | Server administration: branding |
| GET | `/Channels` | Channel | Not needed |  |
| GET | `/Channels/Features` | Channel | Not needed |  |
| GET | `/Channels/Items/Latest` | Channel | Not needed |  |
| GET | `/Channels/{channelId}/Features` | Channel | Not needed |  |
| GET | `/Channels/{channelId}/Items` | Channel | Not needed |  |
| POST | `/Collections` | Collection | Used |  |
| DELETE | `/Collections/{collectionId}/Items` | Collection | Possible addition | Remove an item from a collection |
| POST | `/Collections/{collectionId}/Items` | Collection | Used |  |
| DELETE | `/Devices` | Device | Out of scope | Server administration: devices |
| GET | `/Devices` | Device | Out of scope | Server administration: devices |
| GET | `/Devices/Info` | Device | Out of scope | Server administration: devices |
| GET | `/Devices/Options` | Device | Out of scope | Server administration: devices |
| POST | `/Devices/Options` | Device | Out of scope | Server administration: devices |
| GET | `/DisplayPreferences/{displayPreferencesId}` | DisplayPreference | Used |  |
| POST | `/DisplayPreferences/{displayPreferencesId}` | DisplayPreference | Not needed |  |
| GET | `/Environment/DefaultDirectoryBrowser` | Environment | Out of scope | Server administration: environment |
| GET | `/Environment/DirectoryContents` | Environment | Out of scope | Server administration: environment |
| GET | `/Environment/Drives` | Environment | Out of scope | Server administration: environment |
| GET | `/Environment/ParentPath` | Environment | Out of scope | Server administration: environment |
| POST | `/Environment/ValidatePath` | Environment | Out of scope | Server administration: environment |
| GET | `/Items/Filters` | Filter | Used |  |
| GET | `/Items/Filters2` | Filter | Used |  |
| GET | `/Genres` | Genre | Used |  |
| GET | `/Genres/{genreName}` | Genre | Not needed |  |
| GET | `/Artists/{name}/Images/{imageType}/{imageIndex}` | Image | Out of scope | Music |
| HEAD | `/Artists/{name}/Images/{imageType}/{imageIndex}` | Image | Out of scope | Music |
| DELETE | `/Branding/Splashscreen` | Image | Out of scope | Server administration: branding |
| GET | `/Branding/Splashscreen` | Image | Out of scope | Server administration: branding |
| POST | `/Branding/Splashscreen` | Image | Out of scope | Server administration: branding |
| GET | `/Genres/{name}/Images/{imageType}` | Image | Same as a used route |  |
| HEAD | `/Genres/{name}/Images/{imageType}` | Image | Same as a used route |  |
| GET | `/Genres/{name}/Images/{imageType}/{imageIndex}` | Image | Same as a used route |  |
| HEAD | `/Genres/{name}/Images/{imageType}/{imageIndex}` | Image | Same as a used route |  |
| GET | `/Items/{itemId}/Images` | Image | Used |  |
| DELETE | `/Items/{itemId}/Images/{imageType}` | Image | Used |  |
| GET | `/Items/{itemId}/Images/{imageType}` | Image | Used |  |
| HEAD | `/Items/{itemId}/Images/{imageType}` | Image | Same as a used route |  |
| POST | `/Items/{itemId}/Images/{imageType}` | Image | Used |  |
| DELETE | `/Items/{itemId}/Images/{imageType}/{imageIndex}` | Image | Used |  |
| GET | `/Items/{itemId}/Images/{imageType}/{imageIndex}` | Image | Same as a used route |  |
| HEAD | `/Items/{itemId}/Images/{imageType}/{imageIndex}` | Image | Same as a used route |  |
| POST | `/Items/{itemId}/Images/{imageType}/{imageIndex}` | Image | Used |  |
| POST | `/Items/{itemId}/Images/{imageType}/{imageIndex}/Index` | Image | Used |  |
| GET | `/Items/{itemId}/Images/{imageType}/{imageIndex}/{tag}/{format}/{maxWidth}/{maxHeight}/{percentPlayed}/{unplayedCount}` | Image | Same as a used route |  |
| HEAD | `/Items/{itemId}/Images/{imageType}/{imageIndex}/{tag}/{format}/{maxWidth}/{maxHeight}/{percentPlayed}/{unplayedCount}` | Image | Same as a used route |  |
| GET | `/MusicGenres/{name}/Images/{imageType}` | Image | Out of scope | Music |
| HEAD | `/MusicGenres/{name}/Images/{imageType}` | Image | Out of scope | Music |
| GET | `/MusicGenres/{name}/Images/{imageType}/{imageIndex}` | Image | Out of scope | Music |
| HEAD | `/MusicGenres/{name}/Images/{imageType}/{imageIndex}` | Image | Out of scope | Music |
| GET | `/Persons/{name}/Images/{imageType}` | Image | Same as a used route |  |
| HEAD | `/Persons/{name}/Images/{imageType}` | Image | Same as a used route |  |
| GET | `/Persons/{name}/Images/{imageType}/{imageIndex}` | Image | Same as a used route |  |
| HEAD | `/Persons/{name}/Images/{imageType}/{imageIndex}` | Image | Same as a used route |  |
| GET | `/Studios/{name}/Images/{imageType}` | Image | Same as a used route |  |
| HEAD | `/Studios/{name}/Images/{imageType}` | Image | Same as a used route |  |
| GET | `/Studios/{name}/Images/{imageType}/{imageIndex}` | Image | Same as a used route |  |
| HEAD | `/Studios/{name}/Images/{imageType}/{imageIndex}` | Image | Same as a used route |  |
| DELETE | `/UserImage` | Image | Possible addition | Remove your avatar |
| GET | `/UserImage` | Image | Used |  |
| HEAD | `/UserImage` | Image | Same as a used route |  |
| POST | `/UserImage` | Image | Possible addition | Set your avatar |
| GET | `/Albums/{itemId}/InstantMix` | InstantMix | Out of scope | Music |
| GET | `/Artists/{itemId}/InstantMix` | InstantMix | Out of scope | Music |
| GET | `/Items/{itemId}/InstantMix` | InstantMix | Out of scope | Music |
| GET | `/Playlists/{itemId}/InstantMix` | InstantMix | Out of scope | Music |
| GET | `/Songs/{itemId}/InstantMix` | InstantMix | Out of scope | Music |
| POST | `/Items/RemoteSearch/Apply/{itemId}` | ItemLookup | Used |  |
| POST | `/Items/RemoteSearch/Book` | ItemLookup | Out of scope | Books and audiobooks |
| POST | `/Items/RemoteSearch/BoxSet` | ItemLookup | Possible addition | Identify for collections |
| POST | `/Items/RemoteSearch/Movie` | ItemLookup | Used |  |
| POST | `/Items/RemoteSearch/MusicAlbum` | ItemLookup | Out of scope | Music |
| POST | `/Items/RemoteSearch/MusicArtist` | ItemLookup | Out of scope | Music |
| POST | `/Items/RemoteSearch/MusicVideo` | ItemLookup | Out of scope | Music |
| POST | `/Items/RemoteSearch/Person` | ItemLookup | Possible addition | Identify for people |
| POST | `/Items/RemoteSearch/Series` | ItemLookup | Used |  |
| POST | `/Items/RemoteSearch/Trailer` | ItemLookup | Not needed |  |
| GET | `/Items/{itemId}/ExternalIdInfos` | ItemLookup | Possible addition | Identify by provider id |
| POST | `/Items/{itemId}` | ItemUpdate | Used |  |
| POST | `/Items/{itemId}/ContentType` | ItemUpdate | Out of scope | Server administration: libraries |
| GET | `/Items/{itemId}/MetadataEditor` | ItemUpdate | Possible addition | Official rating picked from a list in Edit Metadata |
| GET | `/Albums/{itemId}/Similar` | Library | Out of scope | Music |
| GET | `/Artists/{itemId}/Similar` | Library | Out of scope | Music |
| DELETE | `/Items` | Library | Not needed |  |
| GET | `/Items` | Library | Used |  |
| GET | `/Items/Counts` | Library | Not needed |  |
| GET | `/Items/Latest` | Library | Used |  |
| GET | `/Items/Root` | Library | Not needed |  |
| DELETE | `/Items/{itemId}` | Library | Used |  |
| GET | `/Items/{itemId}` | Library | Used |  |
| GET | `/Items/{itemId}/Ancestors` | Library | Not needed |  |
| GET | `/Items/{itemId}/Collections` | Library | Possible addition | The collections an item belongs to |
| GET | `/Items/{itemId}/Download` | Library | Used |  |
| GET | `/Items/{itemId}/File` | Library | Same as a used route |  |
| GET | `/Items/{itemId}/Intros` | Library | Possible addition | Intros before a movie (cinema mode) |
| GET | `/Items/{itemId}/LocalTrailers` | Library | Possible addition | Local trailer files played in the player |
| POST | `/Items/{itemId}/Refresh` | Library | Used |  |
| GET | `/Items/{itemId}/Similar` | Library | Used |  |
| GET | `/Items/{itemId}/SpecialFeatures` | Library | Used |  |
| GET | `/Items/{itemId}/ThemeMedia` | Library | Possible addition | Theme songs and videos, planned with Plasma Bigscreen |
| GET | `/Items/{itemId}/ThemeSongs` | Library | Not needed |  |
| GET | `/Items/{itemId}/ThemeVideos` | Library | Not needed |  |
| GET | `/Libraries/AvailableOptions` | Library | Out of scope | Server administration: libraries |
| POST | `/Library/Media/Updated` | Library | Out of scope | Server administration: libraries |
| GET | `/Library/MediaFolders` | Library | Out of scope | Server administration: libraries |
| POST | `/Library/Movies/Added` | Library | Out of scope | Server administration: libraries |
| POST | `/Library/Movies/Updated` | Library | Out of scope | Server administration: libraries |
| GET | `/Library/PhysicalPaths` | Library | Out of scope | Server administration: libraries |
| POST | `/Library/Refresh` | Library | Out of scope | Server administration: libraries |
| POST | `/Library/Series/Added` | Library | Out of scope | Server administration: libraries |
| POST | `/Library/Series/Updated` | Library | Out of scope | Server administration: libraries |
| GET | `/Movies/{itemId}/Similar` | Library | Same as a used route |  |
| GET | `/Shows/{itemId}/Similar` | Library | Same as a used route |  |
| GET | `/Trailers/{itemId}/Similar` | Library | Same as a used route |  |
| GET | `/UserItems/Resume` | Library | Used |  |
| DELETE | `/Library/VirtualFolders` | LibraryStructure | Out of scope | Server administration: libraries |
| GET | `/Library/VirtualFolders` | LibraryStructure | Out of scope | Server administration: libraries |
| POST | `/Library/VirtualFolders` | LibraryStructure | Out of scope | Server administration: libraries |
| POST | `/Library/VirtualFolders/LibraryOptions` | LibraryStructure | Out of scope | Server administration: libraries |
| POST | `/Library/VirtualFolders/Name` | LibraryStructure | Out of scope | Server administration: libraries |
| DELETE | `/Library/VirtualFolders/Paths` | LibraryStructure | Out of scope | Server administration: libraries |
| POST | `/Library/VirtualFolders/Paths` | LibraryStructure | Out of scope | Server administration: libraries |
| POST | `/Library/VirtualFolders/Paths/Update` | LibraryStructure | Out of scope | Server administration: libraries |
| GET | `/LiveTv/ChannelMappingOptions` | LiveTv | Out of scope | Live TV |
| POST | `/LiveTv/ChannelMappings` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Channels` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Channels/{channelId}` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/GuideInfo` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Info` | LiveTv | Out of scope | Live TV |
| DELETE | `/LiveTv/ListingProviders` | LiveTv | Out of scope | Live TV |
| POST | `/LiveTv/ListingProviders` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/ListingProviders/Default` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/ListingProviders/Lineups` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/ListingProviders/SchedulesDirect/Countries` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/LiveRecordings/{recordingId}/stream` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/LiveStreamFiles/{streamId}/stream.{container}` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Programs` | LiveTv | Out of scope | Live TV |
| POST | `/LiveTv/Programs` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Programs/Recommended` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Programs/{programId}` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Recordings` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Recordings/Folders` | LiveTv | Out of scope | Live TV |
| DELETE | `/LiveTv/Recordings/{recordingId}` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Recordings/{recordingId}` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/SeriesTimers` | LiveTv | Out of scope | Live TV |
| POST | `/LiveTv/SeriesTimers` | LiveTv | Out of scope | Live TV |
| DELETE | `/LiveTv/SeriesTimers/{timerId}` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/SeriesTimers/{timerId}` | LiveTv | Out of scope | Live TV |
| POST | `/LiveTv/SeriesTimers/{timerId}` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Timers` | LiveTv | Out of scope | Live TV |
| POST | `/LiveTv/Timers` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Timers/Defaults` | LiveTv | Out of scope | Live TV |
| DELETE | `/LiveTv/Timers/{timerId}` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Timers/{timerId}` | LiveTv | Out of scope | Live TV |
| POST | `/LiveTv/Timers/{timerId}` | LiveTv | Out of scope | Live TV |
| DELETE | `/LiveTv/TunerHosts` | LiveTv | Out of scope | Live TV |
| POST | `/LiveTv/TunerHosts` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/TunerHosts/Types` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Tuners/Discover` | LiveTv | Out of scope | Live TV |
| GET | `/LiveTv/Tuners/Discvover` | LiveTv | Out of scope | Live TV |
| POST | `/LiveTv/Tuners/{tunerId}/Reset` | LiveTv | Out of scope | Live TV |
| GET | `/Localization/Countries` | Localization | Not needed |  |
| GET | `/Localization/Cultures` | Localization | Used |  |
| GET | `/Localization/Options` | Localization | Not needed |  |
| GET | `/Localization/ParentalRatings` | Localization | Possible addition | Official rating picked from a list in Edit Metadata |
| DELETE | `/Audio/{itemId}/Lyrics` | Lyric | Out of scope | Music |
| GET | `/Audio/{itemId}/Lyrics` | Lyric | Out of scope | Music |
| POST | `/Audio/{itemId}/Lyrics` | Lyric | Out of scope | Music |
| GET | `/Audio/{itemId}/RemoteSearch/Lyrics` | Lyric | Out of scope | Music |
| POST | `/Audio/{itemId}/RemoteSearch/Lyrics/{lyricId}` | Lyric | Out of scope | Music |
| GET | `/Providers/Lyrics/{lyricId}` | Lyric | Out of scope | Music |
| GET | `/Items/{itemId}/PlaybackInfo` | MediaInfo | Same as a used route |  |
| POST | `/Items/{itemId}/PlaybackInfo` | MediaInfo | Used |  |
| POST | `/LiveStreams/Close` | MediaInfo | Out of scope | Live TV |
| POST | `/LiveStreams/Open` | MediaInfo | Out of scope | Live TV |
| GET | `/Playback/BitrateTest` | MediaInfo | Possible addition | Bandwidth test before playing from outside the server's network |
| GET | `/MediaSegments/{itemId}` | MediaSegment | Used |  |
| GET | `/Movies/Recommendations` | Movie | Used |  |
| GET | `/Persons` | Person | Used |  |
| GET | `/Persons/{name}` | Person | Not needed |  |
| POST | `/Playlists` | Playlist | Used |  |
| GET | `/Playlists/{playlistId}` | Playlist | Possible addition | A playlist's entries and sharing state in one request |
| POST | `/Playlists/{playlistId}` | Playlist | Used |  |
| DELETE | `/Playlists/{playlistId}/Items` | Playlist | Used |  |
| GET | `/Playlists/{playlistId}/Items` | Playlist | Used |  |
| POST | `/Playlists/{playlistId}/Items` | Playlist | Used |  |
| POST | `/Playlists/{playlistId}/Items/{itemId}/Move/{newIndex}` | Playlist | Used |  |
| GET | `/Playlists/{playlistId}/Users` | Playlist | Possible addition | Share playlists with other users |
| DELETE | `/Playlists/{playlistId}/Users/{userId}` | Playlist | Possible addition | Share playlists with other users |
| GET | `/Playlists/{playlistId}/Users/{userId}` | Playlist | Possible addition | Share playlists with other users |
| POST | `/Playlists/{playlistId}/Users/{userId}` | Playlist | Possible addition | Share playlists with other users |
| GET | `/Packages` | Plugin | Out of scope | Server administration: plugins |
| POST | `/Packages/Installed/{name}` | Plugin | Out of scope | Server administration: plugins |
| DELETE | `/Packages/Installing/{packageId}` | Plugin | Out of scope | Server administration: plugins |
| GET | `/Packages/{name}` | Plugin | Out of scope | Server administration: plugins |
| GET | `/Plugins` | Plugin | Out of scope | Server administration: plugins |
| DELETE | `/Plugins/{pluginId}` | Plugin | Out of scope | Server administration: plugins |
| GET | `/Plugins/{pluginId}/Configuration` | Plugin | Out of scope | Server administration: plugins |
| POST | `/Plugins/{pluginId}/Configuration` | Plugin | Out of scope | Server administration: plugins |
| POST | `/Plugins/{pluginId}/Manifest` | Plugin | Out of scope | Server administration: plugins |
| DELETE | `/Plugins/{pluginId}/{version}` | Plugin | Out of scope | Server administration: plugins |
| POST | `/Plugins/{pluginId}/{version}/Disable` | Plugin | Out of scope | Server administration: plugins |
| POST | `/Plugins/{pluginId}/{version}/Enable` | Plugin | Out of scope | Server administration: plugins |
| GET | `/Plugins/{pluginId}/{version}/Image` | Plugin | Out of scope | Server administration: plugins |
| GET | `/Repositories` | Plugin | Out of scope | Server administration: plugins |
| POST | `/Repositories` | Plugin | Out of scope | Server administration: plugins |
| GET | `/web/ConfigurationPage` | Plugin | Out of scope | Server administration: plugins |
| GET | `/web/ConfigurationPages` | Plugin | Out of scope | Server administration: plugins |
| GET | `/Items/{itemId}/RemoteImages` | RemoteImage | Used |  |
| POST | `/Items/{itemId}/RemoteImages/Download` | RemoteImage | Used |  |
| GET | `/Items/{itemId}/RemoteImages/Providers` | RemoteImage | Used |  |
| GET | `/ScheduledTasks` | ScheduledTask | Out of scope | Server administration: scheduled tasks |
| DELETE | `/ScheduledTasks/Running/{taskId}` | ScheduledTask | Out of scope | Server administration: scheduled tasks |
| POST | `/ScheduledTasks/Running/{taskId}` | ScheduledTask | Out of scope | Server administration: scheduled tasks |
| GET | `/ScheduledTasks/{taskId}` | ScheduledTask | Out of scope | Server administration: scheduled tasks |
| POST | `/ScheduledTasks/{taskId}/Triggers` | ScheduledTask | Out of scope | Server administration: scheduled tasks |
| GET | `/Search/Hints` | Search | Not needed |  |
| GET | `/Sessions` | Session | Used |  |
| POST | `/Sessions/Capabilities` | Session | Same as a used route |  |
| POST | `/Sessions/Capabilities/Full` | Session | Used |  |
| POST | `/Sessions/Logout` | Session | Used |  |
| POST | `/Sessions/Playing` | Session | Used |  |
| POST | `/Sessions/Playing/Ping` | Session | Not needed |  |
| POST | `/Sessions/Playing/Progress` | Session | Used |  |
| POST | `/Sessions/Playing/Stopped` | Session | Used |  |
| POST | `/Sessions/Viewing` | Session | Not needed |  |
| POST | `/Sessions/{sessionId}/Command` | Session | Possible addition | Fuller remote control of other sessions |
| POST | `/Sessions/{sessionId}/Command/{command}` | Session | Possible addition | Fuller remote control of other sessions |
| POST | `/Sessions/{sessionId}/Message` | Session | Possible addition | Messages to other sessions |
| POST | `/Sessions/{sessionId}/Playing` | Session | Used |  |
| POST | `/Sessions/{sessionId}/Playing/{command}` | Session | Used |  |
| POST | `/Sessions/{sessionId}/System/{command}` | Session | Not needed |  |
| DELETE | `/Sessions/{sessionId}/User/{userId}` | Session | Possible addition | Watch together with another user of the server |
| POST | `/Sessions/{sessionId}/User/{userId}` | Session | Possible addition | Watch together with another user of the server |
| POST | `/Sessions/{sessionId}/Viewing` | Session | Not needed |  |
| GET | `/Shows/NextUp` | Show | Used |  |
| GET | `/Shows/Upcoming` | Show | Used |  |
| GET | `/Shows/{seriesId}/Episodes` | Show | Used |  |
| GET | `/Shows/{seriesId}/Seasons` | Show | Used |  |
| POST | `/Startup/Complete` | Startup | Out of scope | Server administration: setup wizard |
| POST | `/Startup/User` | Startup | Out of scope | Server administration: setup wizard |
| GET | `/Studios` | Studio | Used |  |
| GET | `/Studios/{name}` | Studio | Not needed |  |
| GET | `/FallbackFont/Fonts` | Subtitle | Not needed |  |
| GET | `/FallbackFont/Fonts/{name}` | Subtitle | Not needed |  |
| GET | `/Items/{itemId}/RemoteSearch/Subtitles/{language}` | Subtitle | Used |  |
| POST | `/Items/{itemId}/RemoteSearch/Subtitles/{subtitleId}` | Subtitle | Used |  |
| GET | `/Providers/Subtitles/Subtitles/{subtitleId}` | Subtitle | Not needed |  |
| POST | `/Videos/{itemId}/Subtitles` | Subtitle | Used |  |
| DELETE | `/Videos/{itemId}/Subtitles/{index}` | Subtitle | Used |  |
| GET | `/Videos/{itemId}/{mediaSourceId}/Subtitles/{index}/subtitles.m3u8` | Subtitle | Same as a used route |  |
| GET | `/Videos/{routeItemId}/{routeMediaSourceId}/Subtitles/{routeIndex}/Stream.{routeFormat}` | Subtitle | Same as a used route |  |
| GET | `/Videos/{routeItemId}/{routeMediaSourceId}/Subtitles/{routeIndex}/{routeStartPositionTicks}/Stream.{routeFormat}` | Subtitle | Used |  |
| GET | `/Items/Suggestions` | Suggestion | Used |  |
| POST | `/SyncPlay/Buffering` | SyncPlay | Used |  |
| POST | `/SyncPlay/Join` | SyncPlay | Used |  |
| POST | `/SyncPlay/Leave` | SyncPlay | Used |  |
| GET | `/SyncPlay/List` | SyncPlay | Used |  |
| POST | `/SyncPlay/MovePlaylistItem` | SyncPlay | Used |  |
| POST | `/SyncPlay/New` | SyncPlay | Used |  |
| POST | `/SyncPlay/NextItem` | SyncPlay | Used |  |
| POST | `/SyncPlay/Pause` | SyncPlay | Used |  |
| POST | `/SyncPlay/Ping` | SyncPlay | Used |  |
| POST | `/SyncPlay/PreviousItem` | SyncPlay | Used |  |
| POST | `/SyncPlay/Queue` | SyncPlay | Used |  |
| POST | `/SyncPlay/Ready` | SyncPlay | Used |  |
| POST | `/SyncPlay/RemoveFromPlaylist` | SyncPlay | Used |  |
| POST | `/SyncPlay/Seek` | SyncPlay | Used |  |
| POST | `/SyncPlay/SetIgnoreWait` | SyncPlay | Used |  |
| POST | `/SyncPlay/SetNewQueue` | SyncPlay | Used |  |
| POST | `/SyncPlay/SetPlaylistItem` | SyncPlay | Used |  |
| POST | `/SyncPlay/SetRepeatMode` | SyncPlay | Used |  |
| POST | `/SyncPlay/SetShuffleMode` | SyncPlay | Used |  |
| POST | `/SyncPlay/Stop` | SyncPlay | Used |  |
| POST | `/SyncPlay/Unpause` | SyncPlay | Used |  |
| GET | `/SyncPlay/{id}` | SyncPlay | Not needed |  |
| POST | `/ClientLog/Document` | System | Not needed |  |
| GET | `/GetUtcTime` | System | Used |  |
| GET | `/System/ActivityLog/Entries` | System | Out of scope | Server administration: logs |
| GET | `/System/Configuration` | System | Out of scope | Server administration: configuration |
| POST | `/System/Configuration` | System | Out of scope | Server administration: configuration |
| POST | `/System/Configuration/Branding` | System | Out of scope | Server administration: branding |
| GET | `/System/Configuration/MetadataOptions/Default` | System | Out of scope | Server administration: configuration |
| GET | `/System/Configuration/{key}` | System | Out of scope | Server administration: configuration |
| POST | `/System/Configuration/{key}` | System | Out of scope | Server administration: configuration |
| GET | `/System/Endpoint` | System | Possible addition | Bandwidth test before playing from outside the server's network |
| GET | `/System/Info` | System | Out of scope | Server administration: configuration |
| GET | `/System/Info/Public` | System | Used |  |
| GET | `/System/Info/Storage` | System | Out of scope | Server administration: configuration |
| GET | `/System/Logs` | System | Out of scope | Server administration: logs |
| GET | `/System/Logs/Log` | System | Out of scope | Server administration: logs |
| GET | `/System/Ping` | System | Not needed |  |
| POST | `/System/Ping` | System | Not needed |  |
| POST | `/System/Restart` | System | Out of scope | Server administration: configuration |
| POST | `/System/Shutdown` | System | Out of scope | Server administration: configuration |
| GET | `/Videos/{itemId}/Trickplay/{width}/tiles.m3u8` | TrickPlay | Same as a used route |  |
| GET | `/Videos/{itemId}/Trickplay/{width}/{index}.jpg` | TrickPlay | Used |  |
| GET | `/Users` | User | Out of scope | Server administration: users |
| POST | `/Users` | User | Out of scope | Server administration: users |
| POST | `/Users/Configuration` | User | Used |  |
| GET | `/Users/Me` | User | Used |  |
| POST | `/Users/New` | User | Out of scope | Server administration: users |
| POST | `/Users/Password` | User | Possible addition | Change your password |
| GET | `/Users/Public` | User | Used |  |
| DELETE | `/Users/{userId}` | User | Out of scope | Server administration: users |
| GET | `/Users/{userId}` | User | Out of scope | Server administration: users |
| POST | `/Users/{userId}/Policy` | User | Out of scope | Server administration: users |
| DELETE | `/UserFavoriteItems/{itemId}` | UserData | Used |  |
| POST | `/UserFavoriteItems/{itemId}` | UserData | Used |  |
| DELETE | `/UserItems/{itemId}/Rating` | UserData | Not needed |  |
| POST | `/UserItems/{itemId}/Rating` | UserData | Not needed |  |
| GET | `/UserItems/{itemId}/UserData` | UserData | Not needed |  |
| POST | `/UserItems/{itemId}/UserData` | UserData | Used |  |
| DELETE | `/UserPlayedItems/{itemId}` | UserData | Used |  |
| POST | `/UserPlayedItems/{itemId}` | UserData | Used |  |
| GET | `/UserViews` | UserView | Used |  |
| GET | `/UserViews/GroupingOptions` | UserView | Not needed |  |
| POST | `/Videos/MergeVersions` | Video | Possible addition | Group versions, for administrators |
| GET | `/Videos/{itemId}/AdditionalParts` | Video | Possible addition | Multi-part movies played to the end |
| DELETE | `/Videos/{itemId}/AlternateSources` | Video | Possible addition | Split versions, for administrators |
| GET | `/Videos/{itemId}/stream` | Video | Used |  |
| HEAD | `/Videos/{itemId}/stream` | Video | Same as a used route |  |
| GET | `/Videos/{itemId}/stream.{container}` | Video | Same as a used route |  |
| HEAD | `/Videos/{itemId}/stream.{container}` | Video | Same as a used route |  |
| GET | `/Videos/{videoId}/{mediaSourceId}/Attachments/{index}` | Video | Possible addition | Embedded fonts for styled subtitles when the server transcodes |
| GET | `/Years` | Year | Not needed |  |
| GET | `/Years/{year}` | Year | Not needed |  |
