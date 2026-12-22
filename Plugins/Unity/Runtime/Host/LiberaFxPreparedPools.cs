namespace LiberaFx.Unity
{
    /// <summary>#153 the prepared playback pools (docs/site/engine-integration.md#prepared-playback). Pools start small
    /// and grow while effects play; they do not shrink by themselves unless the platform profile sets
    /// preparedPoolIdleTrimSeconds. Call <see cref="Trim"/> at a loading screen or a scene change.</summary>
    public static class LiberaFxPreparedPools
    {
        /// <summary>Hosts playing and idle, growth, refused acquires, trimmed hosts, peaks and Core's byte estimate
        /// (the shared packages left out). All zero before anything was prepared.</summary>
        public static LiberaFxPreparedPoolStatistics Statistics => LiberaFxSharedSimulation.PreparedPoolStatistics;

        /// <summary>Frees idle prepared hosts of every pool down to <paramref name="keep"/> each (0 = each pool's
        /// starting capacity, 16 by default). Playing effects are never touched and the pools grow again when needed;
        /// the memory is returned on a background thread. False before anything was prepared.</summary>
        public static bool Trim(int keep = 0) => LiberaFxSharedSimulation.TrimPreparedPools(keep);
    }
}
