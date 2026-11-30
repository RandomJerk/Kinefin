# Jellyfin API coverage

## Contents

- [Summary](#summary)
- [Connection and accounts](#connection-and-accounts)
- [Browsing and library](#browsing-and-library)
- [Collections and playlists](#collections-and-playlists)
- [Playback](#playback)
- [Images](#images)
- [Sessions and SyncPlay](#sessions-and-syncplay)
- [Metadata editing](#metadata-editing)
- [Live TV](#live-tv)
- [Music and audiobooks](#music-and-audiobooks)
- [Server administration](#server-administration)

Kinefin talks to Jellyfin 12.4 or later through the server's standard API ([architecture: server compatibility](architecture.md#server-compatibility)). This page lists every operation of the [Jellyfin 12.4 OpenAPI specification](https://api.jellyfin.org/openapi/stable/jellyfin-openapi-12.4.json) that is not deprecated, and whether Kinefin calls it. Kinefin calls none of the deprecated ones. The operations are grouped by area: each operation Kinefin covers or could cover sits in the area of its OpenAPI tag, and every out-of-scope one under Server administration. The HLS transcoding routes are not part of the specification: Kinefin plays the transcoding URL the server returns and never builds one.

A change that starts or stops calling an operation updates its row in the same change.

| Status | Meaning |
| --- | --- |
| Used | Kinefin calls it |
| Possible addition | A client feature Kinefin does not have yet; not a commitment, the plans are in [TODO.md](../TODO.md) |
| Not needed | Kinefin covers the need another way, or the operation brings nothing to a movies and series client |
| Same as a used route | Another form of an operation Kinefin calls (a HEAD request, a path variant, the GET form of a POST) |
| Out of scope | Server administration, which Kinefin leaves to the server's web interface |

## Summary

| Status | Operations |
| --- | --- |
| Used | 98 |
| Possible addition | 74 |
| Not needed | 56 |
| Same as a used route | 38 |
| Out of scope | 86 |
| Total | 352 |

## Connection and accounts

Signing in, Quick Connect, the users of the server and its public information. Tags: Authentication, User, System.

| Method | Path | Tag | Status | Note |
| --- | --- | --- | --- | --- |
| POST | `/QuickConnect/Authorize` | Authentication | Possible addition | Approve another device's Quick Connect code |
| GET | `/QuickConnect/Connect` | Authentication | Used |  |
| GET | `/QuickConnect/Enabled` | Authentication | Possible addition | Hide Quick Connect when the server has it off |
| POST | `/QuickConnect/Initiate` | Authentication | Used |  |
| POST | `/Users/AuthenticateByName` | Authentication | Used |  |
| POST | `/Users/AuthenticateWithQuickConnect` | Authentication | Used |  |
| POST | `/Users/ForgotPassword` | Authentication | Possible addition | Forgot password on the sign-in page |
| POST | `/Users/ForgotPassword/Pin` | Authentication | Possible addition | Forgot password on the sign-in page |
| POST | `/ClientLog/Document` | System | Not needed |  |
| GET | `/GetUtcTime` | System | Used |  |
| GET | `/System/Endpoint` | System | Possible addition | Bandwidth test before playing from outside the server's network |
| GET | `/System/Info/Public` | System | Used |  |
| GET | `/System/Ping` | System | Not needed |  |
| POST | `/System/Ping` | System | Not needed |  |
| POST | `/Users/Configuration` | User | Used |  |
| GET | `/Users/Me` | User | Used |  |
| POST | `/Users/Password` | User | Possible addition | Change your password |
| GET | `/Users/Public` | User | Used |  |

## Browsing and library

Home rows, libraries, details pages, search, filters and what you watched or marked. Tags: Library, UserView, Search, Filter, Genre, Person, Studio, Year, Movie, Show, Suggestion, Channel, UserData, DisplayPreference.

| Method | Path | Tag | Status | Note |
| --- | --- | --- | --- | --- |
| GET | `/Channels` | Channel | Not needed |  |
| GET | `/Channels/Features` | Channel | Not needed |  |
| GET | `/Channels/Items/Latest` | Channel | Not needed |  |
| GET | `/Channels/{channelId}/Features` | Channel | Not needed |  |
| GET | `/Channels/{channelId}/Items` | Channel | Not needed |  |
| GET | `/DisplayPreferences/{displayPreferencesId}` | DisplayPreference | Used |  |
| POST | `/DisplayPreferences/{displayPreferencesId}` | DisplayPreference | Not needed |  |
| GET | `/Items/Filters` | Filter | Used |  |
| GET | `/Items/Filters2` | Filter | Used |  |
| GET | `/Genres` | Genre | Used |  |
| GET | `/Genres/{genreName}` | Genre | Not needed |  |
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
| GET | `/Movies/{itemId}/Similar` | Library | Same as a used route |  |
| GET | `/Shows/{itemId}/Similar` | Library | Same as a used route |  |
| GET | `/Trailers/{itemId}/Similar` | Library | Same as a used route |  |
| GET | `/UserItems/Resume` | Library | Used |  |
| GET | `/Movies/Recommendations` | Movie | Used |  |
| GET | `/Persons` | Person | Used |  |
| GET | `/Persons/{name}` | Person | Not needed |  |
| GET | `/Search/Hints` | Search | Not needed |  |
| GET | `/Shows/NextUp` | Show | Used |  |
| GET | `/Shows/Upcoming` | Show | Used |  |
| GET | `/Shows/{seriesId}/Episodes` | Show | Used |  |
| GET | `/Shows/{seriesId}/Seasons` | Show | Used |  |
| GET | `/Studios` | Studio | Used |  |
| GET | `/Studios/{name}` | Studio | Not needed |  |
| GET | `/Items/Suggestions` | Suggestion | Used |  |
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
| GET | `/Years` | Year | Not needed |  |
| GET | `/Years/{year}` | Year | Not needed |  |
| GET | `/Albums/{itemId}/Similar` | Library | Same as a used route |  |
| GET | `/Artists/{itemId}/Similar` | Library | Same as a used route |  |

## Collections and playlists

Tags: Collection, Playlist.

| Method | Path | Tag | Status | Note |
| --- | --- | --- | --- | --- |
| POST | `/Collections` | Collection | Used |  |
| DELETE | `/Collections/{collectionId}/Items` | Collection | Possible addition | Remove an item from a collection |
| POST | `/Collections/{collectionId}/Items` | Collection | Used |  |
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

## Playback

Playback information, video, subtitles, trickplay and media segments. Tags: MediaInfo, Video, Subtitle, TrickPlay, MediaSegment.

| Method | Path | Tag | Status | Note |
| --- | --- | --- | --- | --- |
| GET | `/Items/{itemId}/PlaybackInfo` | MediaInfo | Same as a used route |  |
| POST | `/Items/{itemId}/PlaybackInfo` | MediaInfo | Used |  |
| GET | `/Playback/BitrateTest` | MediaInfo | Possible addition | Bandwidth test before playing from outside the server's network |
| GET | `/MediaSegments/{itemId}` | MediaSegment | Used |  |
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
| GET | `/Videos/{itemId}/Trickplay/{width}/tiles.m3u8` | TrickPlay | Same as a used route |  |
| GET | `/Videos/{itemId}/Trickplay/{width}/{index}.jpg` | TrickPlay | Used |  |
| POST | `/Videos/MergeVersions` | Video | Possible addition | Group versions, for administrators |
| GET | `/Videos/{itemId}/AdditionalParts` | Video | Possible addition | Multi-part movies played to the end |
| DELETE | `/Videos/{itemId}/AlternateSources` | Video | Possible addition | Split versions, for administrators |
| GET | `/Videos/{itemId}/stream` | Video | Used |  |
| HEAD | `/Videos/{itemId}/stream` | Video | Same as a used route |  |
| GET | `/Videos/{itemId}/stream.{container}` | Video | Same as a used route |  |
| HEAD | `/Videos/{itemId}/stream.{container}` | Video | Same as a used route |  |
| GET | `/Videos/{videoId}/{mediaSourceId}/Attachments/{index}` | Video | Possible addition | Embedded fonts for styled subtitles when the server transcodes |
| POST | `/LiveStreams/Close` | MediaInfo | Possible addition | Live TV, after 1.0 |
| POST | `/LiveStreams/Open` | MediaInfo | Not needed |  |

## Images

Tags: Image, RemoteImage.

| Method | Path | Tag | Status | Note |
| --- | --- | --- | --- | --- |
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
| GET | `/Items/{itemId}/RemoteImages` | RemoteImage | Used |  |
| POST | `/Items/{itemId}/RemoteImages/Download` | RemoteImage | Used |  |
| GET | `/Items/{itemId}/RemoteImages/Providers` | RemoteImage | Used |  |
| GET | `/Artists/{name}/Images/{imageType}/{imageIndex}` | Image | Same as a used route |  |
| HEAD | `/Artists/{name}/Images/{imageType}/{imageIndex}` | Image | Same as a used route |  |
| GET | `/MusicGenres/{name}/Images/{imageType}` | Image | Same as a used route |  |
| HEAD | `/MusicGenres/{name}/Images/{imageType}` | Image | Same as a used route |  |
| GET | `/MusicGenres/{name}/Images/{imageType}/{imageIndex}` | Image | Same as a used route |  |
| HEAD | `/MusicGenres/{name}/Images/{imageType}/{imageIndex}` | Image | Same as a used route |  |

## Sessions and SyncPlay

Remote control, playback reporting and watching together. Tags: Session, SyncPlay.

| Method | Path | Tag | Status | Note |
| --- | --- | --- | --- | --- |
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

## Metadata editing

Tags: ItemUpdate, ItemLookup, Localization.

| Method | Path | Tag | Status | Note |
| --- | --- | --- | --- | --- |
| POST | `/Items/RemoteSearch/Apply/{itemId}` | ItemLookup | Used |  |
| POST | `/Items/RemoteSearch/BoxSet` | ItemLookup | Possible addition | Identify for collections |
| POST | `/Items/RemoteSearch/Movie` | ItemLookup | Used |  |
| POST | `/Items/RemoteSearch/Person` | ItemLookup | Possible addition | Identify for people |
| POST | `/Items/RemoteSearch/Series` | ItemLookup | Used |  |
| POST | `/Items/RemoteSearch/Trailer` | ItemLookup | Not needed |  |
| GET | `/Items/{itemId}/ExternalIdInfos` | ItemLookup | Possible addition | Identify by provider id |
| POST | `/Items/{itemId}` | ItemUpdate | Used |  |
| GET | `/Items/{itemId}/MetadataEditor` | ItemUpdate | Possible addition | Official rating picked from a list in Edit Metadata |
| GET | `/Localization/Countries` | Localization | Not needed |  |
| GET | `/Localization/Cultures` | Localization | Used |  |
| GET | `/Localization/Options` | Localization | Not needed |  |
| GET | `/Localization/ParentalRatings` | Localization | Possible addition | Official rating picked from a list in Edit Metadata |
| POST | `/Items/RemoteSearch/Book` | ItemLookup | Possible addition | Audiobooks and books, after 1.0 |
| POST | `/Items/RemoteSearch/MusicAlbum` | ItemLookup | Possible addition | Music, after 1.0 |
| POST | `/Items/RemoteSearch/MusicArtist` | ItemLookup | Possible addition | Music, after 1.0 |
| POST | `/Items/RemoteSearch/MusicVideo` | ItemLookup | Possible addition | Music videos, after 1.0 |

## Live TV

Live TV and recordings, planned after 1.0. Tags: LiveTv.

| Method | Path | Tag | Status | Note |
| --- | --- | --- | --- | --- |
| GET | `/LiveTv/ChannelMappingOptions` | LiveTv | Not needed |  |
| POST | `/LiveTv/ChannelMappings` | LiveTv | Not needed |  |
| GET | `/LiveTv/Channels` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/Channels/{channelId}` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/GuideInfo` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/Info` | LiveTv | Not needed |  |
| DELETE | `/LiveTv/ListingProviders` | LiveTv | Not needed |  |
| POST | `/LiveTv/ListingProviders` | LiveTv | Not needed |  |
| GET | `/LiveTv/ListingProviders/Default` | LiveTv | Not needed |  |
| GET | `/LiveTv/ListingProviders/Lineups` | LiveTv | Not needed |  |
| GET | `/LiveTv/ListingProviders/SchedulesDirect/Countries` | LiveTv | Not needed |  |
| GET | `/LiveTv/LiveRecordings/{recordingId}/stream` | LiveTv | Not needed |  |
| GET | `/LiveTv/LiveStreamFiles/{streamId}/stream.{container}` | LiveTv | Not needed |  |
| GET | `/LiveTv/Programs` | LiveTv | Possible addition | Live TV, after 1.0 |
| POST | `/LiveTv/Programs` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/Programs/Recommended` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/Programs/{programId}` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/Recordings` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/Recordings/Folders` | LiveTv | Possible addition | Live TV, after 1.0 |
| DELETE | `/LiveTv/Recordings/{recordingId}` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/Recordings/{recordingId}` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/SeriesTimers` | LiveTv | Possible addition | Live TV, after 1.0 |
| POST | `/LiveTv/SeriesTimers` | LiveTv | Possible addition | Live TV, after 1.0 |
| DELETE | `/LiveTv/SeriesTimers/{timerId}` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/SeriesTimers/{timerId}` | LiveTv | Possible addition | Live TV, after 1.0 |
| POST | `/LiveTv/SeriesTimers/{timerId}` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/Timers` | LiveTv | Possible addition | Live TV, after 1.0 |
| POST | `/LiveTv/Timers` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/Timers/Defaults` | LiveTv | Possible addition | Live TV, after 1.0 |
| DELETE | `/LiveTv/Timers/{timerId}` | LiveTv | Possible addition | Live TV, after 1.0 |
| GET | `/LiveTv/Timers/{timerId}` | LiveTv | Possible addition | Live TV, after 1.0 |
| POST | `/LiveTv/Timers/{timerId}` | LiveTv | Possible addition | Live TV, after 1.0 |
| DELETE | `/LiveTv/TunerHosts` | LiveTv | Not needed |  |
| POST | `/LiveTv/TunerHosts` | LiveTv | Not needed |  |
| GET | `/LiveTv/TunerHosts/Types` | LiveTv | Not needed |  |
| GET | `/LiveTv/Tuners/Discover` | LiveTv | Not needed |  |
| GET | `/LiveTv/Tuners/Discvover` | LiveTv | Not needed |  |
| POST | `/LiveTv/Tuners/{tunerId}/Reset` | LiveTv | Not needed |  |

## Music and audiobooks

Music with lyrics and audiobooks, planned after 1.0. Tags: Audio, InstantMix, Lyric.

| Method | Path | Tag | Status | Note |
| --- | --- | --- | --- | --- |
| GET | `/Albums/{itemId}/InstantMix` | InstantMix | Possible addition | Music, after 1.0 |
| GET | `/Artists/{itemId}/InstantMix` | InstantMix | Possible addition | Music, after 1.0 |
| DELETE | `/Audio/{itemId}/Lyrics` | Lyric | Possible addition | Music, after 1.0 |
| GET | `/Audio/{itemId}/Lyrics` | Lyric | Possible addition | Music, after 1.0 |
| POST | `/Audio/{itemId}/Lyrics` | Lyric | Possible addition | Music, after 1.0 |
| GET | `/Audio/{itemId}/RemoteSearch/Lyrics` | Lyric | Possible addition | Music, after 1.0 |
| POST | `/Audio/{itemId}/RemoteSearch/Lyrics/{lyricId}` | Lyric | Possible addition | Music, after 1.0 |
| GET | `/Audio/{itemId}/stream` | Audio | Possible addition | Music, after 1.0 |
| HEAD | `/Audio/{itemId}/stream` | Audio | Possible addition | Music, after 1.0 |
| GET | `/Audio/{itemId}/stream.{container}` | Audio | Possible addition | Music, after 1.0 |
| HEAD | `/Audio/{itemId}/stream.{container}` | Audio | Possible addition | Music, after 1.0 |
| GET | `/Audio/{itemId}/universal` | Audio | Not needed |  |
| HEAD | `/Audio/{itemId}/universal` | Audio | Not needed |  |
| GET | `/Items/{itemId}/InstantMix` | InstantMix | Possible addition | Music, after 1.0 |
| GET | `/Playlists/{itemId}/InstantMix` | InstantMix | Possible addition | Music, after 1.0 |
| GET | `/Providers/Lyrics/{lyricId}` | Lyric | Not needed |  |
| GET | `/Songs/{itemId}/InstantMix` | InstantMix | Possible addition | Music, after 1.0 |

## Server administration

Out of scope: Kinefin opens the server's web interface for administration.

| Method | Path | Tag | Status | Note |
| --- | --- | --- | --- | --- |
| GET | `/Auth/Keys` | Authentication | Out of scope | Api keys |
| POST | `/Auth/Keys` | Authentication | Out of scope | Api keys |
| DELETE | `/Auth/Keys/{key}` | Authentication | Out of scope | Api keys |
| GET | `/Auth/PasswordResetProviders` | Authentication | Out of scope | Users |
| GET | `/Auth/Providers` | Authentication | Out of scope | Users |
| GET | `/Backup` | Backup | Out of scope | Backups |
| POST | `/Backup/Create` | Backup | Out of scope | Backups |
| GET | `/Backup/Manifest` | Backup | Out of scope | Backups |
| POST | `/Backup/Restore` | Backup | Out of scope | Backups |
| GET | `/Branding/Configuration` | Branding | Out of scope | Branding |
| GET | `/Branding/Css` | Branding | Out of scope | Branding |
| GET | `/Branding/Css.css` | Branding | Out of scope | Branding |
| DELETE | `/Devices` | Device | Out of scope | Devices |
| GET | `/Devices` | Device | Out of scope | Devices |
| GET | `/Devices/Info` | Device | Out of scope | Devices |
| GET | `/Devices/Options` | Device | Out of scope | Devices |
| POST | `/Devices/Options` | Device | Out of scope | Devices |
| GET | `/Environment/DefaultDirectoryBrowser` | Environment | Out of scope | Environment |
| GET | `/Environment/DirectoryContents` | Environment | Out of scope | Environment |
| GET | `/Environment/Drives` | Environment | Out of scope | Environment |
| GET | `/Environment/ParentPath` | Environment | Out of scope | Environment |
| POST | `/Environment/ValidatePath` | Environment | Out of scope | Environment |
| DELETE | `/Branding/Splashscreen` | Image | Out of scope | Branding |
| GET | `/Branding/Splashscreen` | Image | Out of scope | Branding |
| POST | `/Branding/Splashscreen` | Image | Out of scope | Branding |
| POST | `/Items/{itemId}/ContentType` | ItemUpdate | Out of scope | Libraries |
| GET | `/Libraries/AvailableOptions` | Library | Out of scope | Libraries |
| POST | `/Library/Media/Updated` | Library | Out of scope | Libraries |
| GET | `/Library/MediaFolders` | Library | Out of scope | Libraries |
| POST | `/Library/Movies/Added` | Library | Out of scope | Libraries |
| POST | `/Library/Movies/Updated` | Library | Out of scope | Libraries |
| GET | `/Library/PhysicalPaths` | Library | Out of scope | Libraries |
| POST | `/Library/Refresh` | Library | Out of scope | Libraries |
| POST | `/Library/Series/Added` | Library | Out of scope | Libraries |
| POST | `/Library/Series/Updated` | Library | Out of scope | Libraries |
| DELETE | `/Library/VirtualFolders` | LibraryStructure | Out of scope | Libraries |
| GET | `/Library/VirtualFolders` | LibraryStructure | Out of scope | Libraries |
| POST | `/Library/VirtualFolders` | LibraryStructure | Out of scope | Libraries |
| POST | `/Library/VirtualFolders/LibraryOptions` | LibraryStructure | Out of scope | Libraries |
| POST | `/Library/VirtualFolders/Name` | LibraryStructure | Out of scope | Libraries |
| DELETE | `/Library/VirtualFolders/Paths` | LibraryStructure | Out of scope | Libraries |
| POST | `/Library/VirtualFolders/Paths` | LibraryStructure | Out of scope | Libraries |
| POST | `/Library/VirtualFolders/Paths/Update` | LibraryStructure | Out of scope | Libraries |
| GET | `/Packages` | Plugin | Out of scope | Plugins |
| POST | `/Packages/Installed/{name}` | Plugin | Out of scope | Plugins |
| DELETE | `/Packages/Installing/{packageId}` | Plugin | Out of scope | Plugins |
| GET | `/Packages/{name}` | Plugin | Out of scope | Plugins |
| GET | `/Plugins` | Plugin | Out of scope | Plugins |
| DELETE | `/Plugins/{pluginId}` | Plugin | Out of scope | Plugins |
| GET | `/Plugins/{pluginId}/Configuration` | Plugin | Out of scope | Plugins |
| POST | `/Plugins/{pluginId}/Configuration` | Plugin | Out of scope | Plugins |
| POST | `/Plugins/{pluginId}/Manifest` | Plugin | Out of scope | Plugins |
| DELETE | `/Plugins/{pluginId}/{version}` | Plugin | Out of scope | Plugins |
| POST | `/Plugins/{pluginId}/{version}/Disable` | Plugin | Out of scope | Plugins |
| POST | `/Plugins/{pluginId}/{version}/Enable` | Plugin | Out of scope | Plugins |
| GET | `/Plugins/{pluginId}/{version}/Image` | Plugin | Out of scope | Plugins |
| GET | `/Repositories` | Plugin | Out of scope | Plugins |
| POST | `/Repositories` | Plugin | Out of scope | Plugins |
| GET | `/web/ConfigurationPage` | Plugin | Out of scope | Plugins |
| GET | `/web/ConfigurationPages` | Plugin | Out of scope | Plugins |
| GET | `/ScheduledTasks` | ScheduledTask | Out of scope | Scheduled tasks |
| DELETE | `/ScheduledTasks/Running/{taskId}` | ScheduledTask | Out of scope | Scheduled tasks |
| POST | `/ScheduledTasks/Running/{taskId}` | ScheduledTask | Out of scope | Scheduled tasks |
| GET | `/ScheduledTasks/{taskId}` | ScheduledTask | Out of scope | Scheduled tasks |
| POST | `/ScheduledTasks/{taskId}/Triggers` | ScheduledTask | Out of scope | Scheduled tasks |
| POST | `/Startup/Complete` | Startup | Out of scope | Setup wizard |
| POST | `/Startup/User` | Startup | Out of scope | Setup wizard |
| GET | `/System/ActivityLog/Entries` | System | Out of scope | Logs |
| GET | `/System/Configuration` | System | Out of scope | Configuration |
| POST | `/System/Configuration` | System | Out of scope | Configuration |
| POST | `/System/Configuration/Branding` | System | Out of scope | Branding |
| GET | `/System/Configuration/MetadataOptions/Default` | System | Out of scope | Configuration |
| GET | `/System/Configuration/{key}` | System | Out of scope | Configuration |
| POST | `/System/Configuration/{key}` | System | Out of scope | Configuration |
| GET | `/System/Info` | System | Out of scope | Configuration |
| GET | `/System/Info/Storage` | System | Out of scope | Configuration |
| GET | `/System/Logs` | System | Out of scope | Logs |
| GET | `/System/Logs/Log` | System | Out of scope | Logs |
| POST | `/System/Restart` | System | Out of scope | Configuration |
| POST | `/System/Shutdown` | System | Out of scope | Configuration |
| GET | `/Users` | User | Out of scope | Users |
| POST | `/Users` | User | Out of scope | Users |
| POST | `/Users/New` | User | Out of scope | Users |
| DELETE | `/Users/{userId}` | User | Out of scope | Users |
| GET | `/Users/{userId}` | User | Out of scope | Users |
| POST | `/Users/{userId}/Policy` | User | Out of scope | Users |
