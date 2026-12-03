// URL helpers (header-only, no exceptions; also used by the unit tests).
#pragma once
#include <cctype>
#include <cstdio>
#include <string>

namespace ba
{
inline std::string Trim( const std::string& s )
{
	size_t a = 0, b = s.size();
	while( a < b && std::isspace( (unsigned char)s[ a ] ) )
		++a;
	while( b > a && std::isspace( (unsigned char)s[ b - 1 ] ) )
		--b;
	return s.substr( a, b - a );
}

inline std::string Lower( std::string s )
{
	for( char& c : s )
		c = (char)std::tolower( (unsigned char)c );
	return s;
}

inline bool StartsWithNoCase( const std::string& s, const char* prefix )
{
	size_t n = 0;
	for( ; prefix[ n ]; ++n )
		if( n >= s.size() || std::tolower( (unsigned char)s[ n ] ) != std::tolower( (unsigned char)prefix[ n ] ) )
			return false;
	return true;
}

/// True for "C:\x", "C:/x", "\\server\share", "/abs/path" and "~/x".
inline bool LooksLikeLocalPath( const std::string& s )
{
	if( s.size() >= 3 && std::isalpha( (unsigned char)s[ 0 ] ) && s[ 1 ] == ':' && ( s[ 2 ] == '\\' || s[ 2 ] == '/' ) )
		return true;
	if( s.size() >= 2 && s[ 0 ] == '\\' && s[ 1 ] == '\\' )
		return true;
	if( !s.empty() && s[ 0 ] == '/' )
		return true;
	if( s.size() >= 2 && s[ 0 ] == '~' && s[ 1 ] == '/' )
		return true;
	return false;
}

/// Converts a local path (UTF-8) to a file:// URL. `home` replaces a leading "~".
inline std::string PathToFileUrl( std::string path, const std::string& home = std::string() )
{
	if( path.size() >= 2 && path[ 0 ] == '~' && path[ 1 ] == '/' )
		path = home + path.substr( 1 );
	for( char& c : path )
		if( c == '\\' )
			c = '/';
	std::string url;
	if( path.size() >= 2 && path[ 0 ] == '/' && path[ 1 ] == '/' )
		url = "file:";// UNC: //server/share -> file://server/share
	else if( !path.empty() && path[ 0 ] == '/' )
		url = "file://";
	else
		url = "file:///";// C:/x
	for( unsigned char c : path )
	{
		if( c == ' ' || c == '#' || c == '%' || c == '?' || c == '"' || c == '<' || c == '>' || c == '`' || c < 0x20 )
		{
			char buf[ 4 ];
			std::snprintf( buf, sizeof( buf ), "%%%02X", c );
			url += buf;
		}
		else
			url += (char)c;
	}
	return url;
}

/// Turns whatever the user typed into something Chromium can load:
///   ""                    -> about:blank
///   "resolume.com"        -> https://resolume.com
///   "localhost:3000/x"    -> http://localhost:3000/x
///   "192.168.1.10:8080"   -> http://192.168.1.10:8080
///   "C:\shows\index.html" -> file:///C:/shows/index.html
///   anything with a scheme ("https://", "file:", "data:", "about:") is kept.
inline std::string NormalizeUrl( const std::string& input, const std::string& home = std::string() )
{
	std::string s = Trim( input );
	if( s.empty() )
		return "about:blank";
	if( LooksLikeLocalPath( s ) )
		return PathToFileUrl( s, home );

	// Has a scheme? letters/digits/+-. followed by ':' (and not a host:port like "localhost:3000").
	size_t colon = s.find( ':' );
	if( colon != std::string::npos && colon > 0 )
	{
		bool schemeChars = std::isalpha( (unsigned char)s[ 0 ] ) != 0;
		for( size_t i = 1; i < colon && schemeChars; ++i )
		{
			unsigned char c = (unsigned char)s[ i ];
			schemeChars     = std::isalnum( c ) || c == '+' || c == '-' || c == '.';
		}
		bool portFollows = colon + 1 < s.size() && std::isdigit( (unsigned char)s[ colon + 1 ] );
		if( schemeChars && !portFollows )
			return s;
	}

	std::string host = s.substr( 0, s.find_first_of( ":/?#" ) );
	std::string lh   = Lower( host );
	bool numeric     = !host.empty();
	for( char c : host )
		if( !std::isdigit( (unsigned char)c ) && c != '.' )
			numeric = false;
	bool local = lh == "localhost" || numeric || ( lh.size() > 6 && lh.compare( lh.size() - 6, 6, ".local" ) == 0 );
	return ( local ? "http://" : "https://" ) + s;
}

/// JSON/JavaScript string literal (with quotes).
inline std::string JsString( const std::string& s )
{
	std::string r = "\"";
	for( unsigned char c : s )
	{
		switch( c )
		{
		case '"': r += "\\\""; break;
		case '\\': r += "\\\\"; break;
		case '\n': r += "\\n"; break;
		case '\r': r += "\\r"; break;
		case '\t': r += "\\t"; break;
		case '<': r += "\\u003c"; break;// keeps "</script>" harmless
		default:
			if( c < 0x20 )
			{
				char buf[ 8 ];
				std::snprintf( buf, sizeof( buf ), "\\u%04x", c );
				r += buf;
			}
			else
				r += (char)c;
		}
	}
	// U+2028 / U+2029 are line terminators in older JS engines.
	size_t p = 0;
	while( ( p = r.find( "\xE2\x80\xA8", p ) ) != std::string::npos )
		r.replace( p, 3, "\\u2028" );
	p = 0;
	while( ( p = r.find( "\xE2\x80\xA9", p ) ) != std::string::npos )
		r.replace( p, 3, "\\u2029" );
	return r + "\"";
}

/// Copies a std::string into a fixed char array, always NUL-terminated (truncates on a UTF-8 boundary).
template< size_t N >
inline void CopyText( char ( &dst )[ N ], const std::string& src )
{
	size_t n = src.size() < N - 1 ? src.size() : N - 1;
	while( n > 0 && n < src.size() && ( (unsigned char)src[ n ] & 0xC0 ) == 0x80 )
		--n;// do not cut a multi-byte character
	for( size_t i = 0; i < n; ++i )
		dst[ i ] = src[ i ];
	for( size_t i = n; i < N; ++i )
		dst[ i ] = 0;
}

}// namespace ba
